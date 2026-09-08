import json
import re
import subprocess
import time
from collections.abc import Iterable
from typing import TypeAlias, cast

JsonValue: TypeAlias = (
    None | bool | int | float | str | list["JsonValue"] | dict[str, "JsonValue"]
)

DEFAULT_IMAGE = "frrouting/frr:latest"

# Every daemon frrouting/frr ships in /etc/frr/daemons, off by default.
KNOWN_DAEMONS: tuple[str, ...] = (
    "zebra",
    "staticd",
    "bgpd",
    "ospfd",
    "ospf6d",
    "ripd",
    "ripngd",
    "isisd",
    "pimd",
    "pim6d",
    "ldpd",
    "nhrpd",
    "eigrpd",
    "babeld",
    "sharpd",
    "pbrd",
    "bfdd",
    "fabricd",
    "vrrpd",
    "pathd",
)

# Config-section keyword -> daemon name, for detecting which daemons a
# pushed frr.conf actually needs (see FrrContainerPeer._daemons_for_config).
# Longest keyword first so "ospf6"/"pim6" match before "ospf"/"pim".
_SECTION_KEYWORD_TO_DAEMON: tuple[tuple[str, str], ...] = (
    ("ospf6", "ospf6d"),
    ("pim6", "pim6d"),
    ("bgp", "bgpd"),
    ("ospf", "ospfd"),
    ("ripng", "ripngd"),
    ("rip", "ripd"),
    ("isis", "isisd"),
    ("pim", "pimd"),
    ("eigrp", "eigrpd"),
)


class FrrPeerError(Exception):
    pass


class FrrContainerPeer(object):
    # One `frrouting/frr` container, playing a TopoRouter's role but for
    # real FRR - same lifecycle/config/vtysh shape, over `docker exec`.
    # Each instance figures out its own daemon set from its own frr.conf
    # (see _daemons_for_config); nothing is threaded in from Topogen, so
    # peers stay independent of one another and of the topology object.

    def __init__(
        self,
        name: str,
        image: str = DEFAULT_IMAGE,
    ) -> None:
        self.name: str = name
        self.image: str = image
        self.daemons: set[str] = {"zebra", "staticd"}
        self._container_id: str | None = None

    @staticmethod
    def _daemons_for_config(config_text: str) -> set[str]:
        # Scans a pushed frr.conf's top-level "router <proto> ..." / bare
        # section lines for which daemons it actually exercises, the same
        # way a human picks daemons to flip on in /etc/frr/daemons.
        found: set[str] = set()
        for raw in config_text.splitlines():
            line = raw.strip()
            match = re.match(r"router\s+(\S+)", line)
            keyword = match.group(1) if match else (line if line in ("bfd",) else None)
            if keyword is None:
                continue
            for prefix, daemon in _SECTION_KEYWORD_TO_DAEMON:
                if keyword.startswith(prefix):
                    found.add(daemon)
                    break
            else:
                if keyword == "bfd":
                    found.add("bfdd")
        return found

    # LIFECYCLE

    def start(self) -> None:
        # Starts the container detached with NET_ADMIN/NET_RAW/SYS_ADMIN
        # (zebra's privs_init() refuses to start without all three - it
        # cap_set_proc()s to exactly that set on boot, see frrcommon.sh)
        # and IPv4/IPv6 forwarding sysctls.
        if self._container_id is not None:
            return

        cmd: list[str] = [
            "docker", "run", "-d", "--name", self.name, "--hostname", self.name,
            "--cap-add=NET_ADMIN", "--cap-add=NET_RAW", "--cap-add=SYS_ADMIN",
            "--sysctl", "net.ipv4.ip_forward=1",
            "--sysctl", "net.ipv6.conf.all.forwarding=1", self.image,
        ]

        proc: subprocess.CompletedProcess[bytes] = subprocess.run(
            cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE
        )

        if proc.returncode != 0:
            raise FrrPeerError(
                "docker run failed for {}: {}".format(
                    self.name, proc.stderr.decode(errors="replace")
                )
            )
        self._container_id = proc.stdout.decode().strip()

        self._enable_daemons()
        self._wait_vtysh_ready()

    def stop(self) -> None:
        if self._container_id is None:
            return

        _ = subprocess.run(
            ["docker", "rm", "-f", self.name],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        self._container_id = None

    def is_alive(self):
        if self._container_id is None:
            return False
        proc: subprocess.CompletedProcess[bytes] = subprocess.run(
            ["docker", "inspect", "-f", "{{.State.Running}}", self.name],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        return proc.returncode == 0 and proc.stdout.decode().strip() == "true"

    def pid(self) -> int:
        # Host PID of the container's main process - what vrlib.netns uses
        # (as /proc/<pid>/ns/net) to move a veth end into this container.
        if self._container_id is None:
            raise FrrPeerError("{}: not started".format(self.name))
        proc: subprocess.CompletedProcess[bytes] = subprocess.run(
            ["docker", "inspect", "-f", "{{.State.Pid}}", self.name],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        if proc.returncode != 0:
            raise FrrPeerError(
                "docker inspect failed for {}: {}".format(
                    self.name, proc.stderr.decode(errors="replace")
                )
            )
        return int(proc.stdout.decode().strip())

    # CONFIG / EXEC

    def exec_(self, args: Iterable[str], check: bool = True, input_text: str | None = None) -> str:
        args_list: list[str] = list(args)
        proc: subprocess.CompletedProcess[bytes] = subprocess.run(
            ["docker", "exec", "-i", self.name] + args_list,
            input=input_text.encode() if input_text is not None else None,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        if check and proc.returncode != 0:
            raise FrrPeerError(
                "docker exec {} {} failed: {}".format(
                    self.name, " ".join(args), proc.stderr.decode(errors="replace")
                )
            )
        return proc.stdout.decode(errors="replace")

    def _enable_daemons(self) -> None:
        # frrouting/frr's entrypoint reads /etc/frr/daemons for "<name>=yes"
        # lines and only starts those. zebra and staticd aren't gated by
        # this file at all in the official image (no "zebra="/"staticd="
        # line exists - they're started unconditionally), so there's
        # nothing to flip for them; only sed the real, file-gated daemons.
        new_daemons = [d for d in self.daemons if d not in ("zebra", "staticd")]

        if not new_daemons:
            return

        for daemon in new_daemons:
            _ = self.exec_(
                [
                    "sed",
                    "-i",
                    "s/^{}=no/{}=yes/".format(daemon, daemon),
                    "/etc/frr/daemons",
                ]
            )

        # Re-running the container's own entrypoint (`docker-start`, which
        # is just `watchfrr $(daemon_list)`) here would try to grab
        # watchfrr's pidfile lock a second time and fail ("already
        # running") without starting anything new - watchfrr is always
        # already running by this point, started by the container's own
        # entrypoint at `docker run`. Force-restarting watchfrr instead
        # (`frrinit.sh restart`) is worse: it kills the watchfrr process
        # the entrypoint script is blocked waiting on, which takes the
        # whole container down with it. Starting each newly-enabled daemon
        # directly via frrcommon.sh's own daemon_start (the same function
        # docker-start's daemon_list/daemon_start pair uses per daemon)
        # sidesteps both - no pidfile conflict, no watchfrr restart. It
        # doesn't register the daemon with the already-running watchfrr
        # (so it won't be auto-respawned if it crashes), but it comes up
        # fully wired to the running zebra over the normal FRR unix
        # sockets, which is all a test needs.
        script = (
            'if [ -r "/lib/lsb/init-functions" ]; then . /lib/lsb/init-functions; '
            "else log_success_msg() { :; }; log_warning_msg() { :; }; "
            "log_failure_msg() { :; }; fi; "
            "source /usr/lib/frr/frrcommon.sh; "
            + "; ".join("daemon_start {}".format(daemon) for daemon in new_daemons)
        )
        _ = self.exec_(["bash", "-c", script])

    def _wait_vtysh_ready(self, timeout: float = 15) -> None:
        deadline: float = time.time() + timeout
        last_err: FrrPeerError | None = None

        while time.time() < deadline:
            try:
                _ = self.exec_(["vtysh", "-c", "show version"])
                return
            except FrrPeerError as error:
                last_err = error
                time.sleep(0.5)
        raise FrrPeerError(
            "{}: vtysh never became ready: {}".format(self.name, last_err)
        )

    def vtysh_cmd(self, command: str, isjson: bool = False, raises: bool = True) -> str | dict[str, JsonValue]:
        # Same call shape as TopoRouter.vtysh_cmd(), driving real FRR the
        # normal topotest way (vtysh -c ...).
        if "\n" in command:
            return self.vtysh_multicmd(command, raises=raises)

        output = self.exec_(["vtysh", "-c", command], check=raises)

        if not isjson:
            return output

        try:
            result: JsonValue = cast(JsonValue, json.loads(output))
            if isinstance(result, dict):
                return result
            return {}
        except ValueError:
            return {}

    def vtysh_multicmd(self, commands: str | Iterable[str], raises: bool = True) -> str:
        text: str = (commands if isinstance(commands, str) else "\n".join(commands))
        return self.exec_(["vtysh"], check=raises, input_text=text)

    def load_frr_config(self, config_text: str) -> None:
        # Turns on whatever daemons this config actually exercises (beyond
        # the always-on zebra+staticd) before reloading, so a peer never
        # needs its daemon set told to it from outside - see
        # _daemons_for_config().
        needed = self._daemons_for_config(config_text)
        if not needed <= self.daemons:
            self.daemons |= needed
            self._enable_daemons()
            self._wait_vtysh_ready()

        _ = self.exec_(["sh", "-c", "cat > /etc/frr/frr.conf"], input_text=config_text)
        _ = self.exec_(["vtysh", "-b"])  # reload from /etc/frr/frr.conf
