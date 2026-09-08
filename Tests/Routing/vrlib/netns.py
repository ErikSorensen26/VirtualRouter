import os
import shlex
import subprocess
from typing import Any, Literal, Protocol

_ip: str = "ip"


class NetnsError(Exception):
    pass

class ContainerProtocol(Protocol):
    name: str
    def pid(self) -> int:
        ...

def require_privileges():
    if os.geteuid() == 0:
        return
    # A non-root CAP_NET_ADMIN is possible but uncommon; just probe.
    probe: subprocess.CompletedProcess[bytes] = subprocess.run(
        ["ip", "netns", "add", "__vrlib_probe__"],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if probe.returncode == 0:
        _ = subprocess.run(["ip", "netns", "del", "__vrlib_probe__"], check=False)
        return
    raise NetnsError(
        "vrlib needs CAP_NET_ADMIN to create network namespaces/veth links "
        + "(run as root, or grant the capability). ip netns add failed: {}".format(
            probe.stderr.decode(errors="replace").strip()
        )
    )


def _run(args: list[str], check: bool = True):
    proc = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if check and proc.returncode != 0:
        raise NetnsError(
            "command failed: {}\n{}".format(
                " ".join(shlex.quote(a) for a in args),
                proc.stderr.decode(errors="replace"),
            )
        )
    return proc


class NamedNetns(object):
    def __init__(self, name: str):
        self.name: str = name
        self._created: bool = False

    def create(self) -> None:
        if self._created:
            return

        _ = _run([_ip, "netns", "add", self.name])
        self._created = True

        # Bring up loopback inside the namespace - most daemons expect it.
        _ = self.exec_(["ip", "link", "set", "lo", "up"])

    def destroy(self) -> None:
        if not self._created:
            return
        _ = _run([_ip, "netns", "del", self.name], check=False)
        self._created = False

    def move_target(self) -> str:
        # The `ip link set <if> netns <TARGET>` argument for this namespace.
        return self.name

    def exec_(self, args: list[str], check: bool = True) -> subprocess.CompletedProcess[bytes]:
        return _run([_ip, "netns", "exec", self.name] + args, check=check)

    def popen(self, args: list[str], **kwargs: Any) -> "subprocess.Popen[Any]":  # noqa: ANN401 - passthrough to Popen's own overloads
        return subprocess.Popen([_ip, "netns", "exec", self.name] + args, **kwargs)



class ContainerNetns(object):
    def __init__(self, container: ContainerProtocol):
        self.container: ContainerProtocol = container
        self.name: str = container.name

    def create(self) -> None:
        pass

    def destroy(self) -> None:
        pass

    def move_target(self) -> str:
        return str(self.container.pid())

    def exec_(self, args: list[str], check: bool = True) -> subprocess.CompletedProcess[bytes]:
        pid: int = self.container.pid()
        proc: subprocess.CompletedProcess[bytes] = subprocess.run(
            ["nsenter", "-t", str(pid), "--net"] + args,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )

        if check and proc.returncode != 0:
            raise NetnsError(
                "nsenter into {} (pid {}) failed running {}: {}".format(
                    self.name,
                    pid,
                    " ".join(shlex.quote(a) for a in args),
                    proc.stderr.decode(errors="replace"),
                )
            )

        return proc

class VethLink(object):
    # A veth pair with each end moved into a different namespace - the
    # "cable" between two VirtualRouter interfaces.

    def __init__(self, name_a: str, netns_a: NamedNetns | ContainerNetns, ifname_a: str,
                 name_b: str, netns_b: NamedNetns | ContainerNetns, ifname_b: str) -> None:
        self.name_a: str = name_a
        self.name_b: str = name_b
        self.netns_a: NamedNetns | ContainerNetns = netns_a
        self.netns_b: NamedNetns | ContainerNetns = netns_b
        self.ifname_a: str = ifname_a
        self.ifname_b: str = ifname_b
        self._created: bool = False

    def create(self) -> None:
        if self._created:
            return
        _ = _run([_ip, "link", "add", self.name_a, "type", "veth", "peer", "name", self.name_b])
        _ = _run([_ip, "link", "set", self.name_a, "netns", self.netns_a.move_target()])
        _ = _run([_ip, "link", "set", self.name_b, "netns", self.netns_b.move_target()])

        _ = self.netns_a.exec_(["ip", "link", "set", self.name_a, "name", self.ifname_a])
        _ = self.netns_b.exec_(["ip", "link", "set", self.name_b, "name", self.ifname_b])

        _ = self.netns_a.exec_(["ip", "link", "set", self.ifname_a, "up"])
        _ = self.netns_b.exec_(["ip", "link", "set", self.ifname_b, "up"])
        self._created = True

    def destroy(self) -> None:
        if not self._created:
            return
        _ = self.netns_a.exec_(["ip", "link", "del", self.ifname_a], check=False)
        self._created = False

    def set_addr(self, side: Literal["a", "b"], cidr: str):
        # side: 'a' or 'b'. cidr: e.g. '10.0.0.1/24'.
        netns, ifname = (
            (self.netns_a, self.ifname_a) if side == "a" else (self.netns_b, self.ifname_b)
        )
        _ = netns.exec_(["ip", "addr", "add", cidr, "dev", ifname])
