import json
import subprocess
import time
from collections.abc import Iterable
from typing import TypeAlias, cast

JsonValue: TypeAlias = (
    None | bool | int | float | str | list["JsonValue"] | dict[str, "JsonValue"]
)

DEFAULT_IMAGE = "frrouting/frr:latest"


class FrrPeerError(Exception):
    pass


class FrrContainerPeer(object):
    # One `frrouting/frr` container, playing a TopoRouter's role but for
    # real FRR - same lifecycle/vtysh shape, over `docker exec`.

    def __init__(
        self,
        name: str,
        image: str = DEFAULT_IMAGE,
    ) -> None:
        self.name: str = name
        self.image: str = image
        self._container_id: str | None = None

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
