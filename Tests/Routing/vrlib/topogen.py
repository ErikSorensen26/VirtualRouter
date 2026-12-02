from __future__ import annotations

import inspect
import itertools
import json
import os
import re
import tempfile
from collections.abc import Iterable, Mapping, Sequence
from typing import TYPE_CHECKING, TypeAlias, cast

from . import netns as netns_mod
from . import textjson
from .frrpeer import FrrContainerPeer, JsonValue
from .rest import RestError
from .router import (
    RestRouterSession,
    VirtualRouterError,
    VirtualRouterSession,
)

if TYPE_CHECKING:
    from .topojson import TopoJson

_global_tgen: "Topogen | None" = None

TopoDef: TypeAlias = Mapping[str, "Sequence[str] | Mapping[str, object]"] | Sequence[str]


def get_topogen(topo: object | None = None) -> "Topogen | None":
    # Returns the current module-global Topogen instance (or None).
    global _global_tgen
    if topo is not None and _global_tgen is not None:
        _global_tgen.topo = topo
    return _global_tgen


def set_topogen(tgen: "Topogen") -> None:
    global _global_tgen
    _global_tgen = tgen


def _default_binary() -> str:
    here = os.path.dirname(os.path.abspath(__file__))
    repo_root = os.path.abspath(os.path.join(here, "..", "..", ".."))
    return os.path.join(repo_root, "build", "VirtualRouterExec")


class TopoRouter(object):
    RD_ZEBRA: str = "zebra"
    RD_STATIC: str = "staticd"
    RD_BGP: str = "bgpd"
    RD_OSPF: str = "ospfd"
    RD_OSPF6: str = "ospf6d"
    RD_EIGRP: str = "eigrpd"
    RD_ISIS: str = "isisd"
    RD_RIP: str = "ripd"
    RD_RIPNG: str = "ripngd"
    RD_PIM: str = "pimd"
    RD_PIM6: str = "pim6d"
    RD_LDP: str = "ldpd"
    RD_BFD: str = "bfdd"
    RD_PBR: str = "pbrd"
    RD_MGMTD: str = "mgmtd"

    def __init__(
        self,
        tgen: "Topogen",
        name: str,
        binary: str | None = None,
        cwd: str | None = None,
        startup_config: str | None = None,
        transport: str | None = None,
        mgmt_index: int = 0,
    ) -> None:
        self.tgen: "Topogen" = tgen
        self.name: str = name
        self.logger: "_SimpleLogger" = tgen.logger
        binary = binary or tgen.binary
        cwd = cwd or os.path.dirname(binary)

        self.netns: netns_mod.NamedNetns = netns_mod.NamedNetns(
            "vr-{}-{}".format(tgen.modname, name)
        )

        self.links: dict[str, str] = {}
        self.transport: str = transport or tgen.transport
        self.mgmt_index: int = mgmt_index
        self.mgmt: netns_mod.ManagementLink | None = (
            netns_mod.ManagementLink(mgmt_index, self.netns)
            if self.transport == "rest"
            else None
        )
        self._prepared: bool = False
        self._started: bool = False

        if self.transport == "rest":
            self.session: VirtualRouterSession | RestRouterSession = RestRouterSession(
                binary,
                host=self.mgmt.router_address if self.mgmt is not None else "127.0.0.1",
                port=tgen.rest_port_for(mgmt_index),
                token=tgen.rest_token,
                cwd=cwd,
                name=name,
                netns=self.netns,
                startup_config=startup_config,
                log_path=os.path.join(tgen.work_dir, "{}.log".format(name)),
                timeout=tgen.rest_timeout,
            )
        else:
            self.session = VirtualRouterSession(
                binary,
                cwd=cwd,
                name=name,
                netns=self.netns,
                startup_config=startup_config,
            )

    def __str__(self) -> str:
        return "TopoRouter<name={}>".format(self.name)

    def prepare(self) -> None:
        """Create the namespace (and management link) before links are wired."""
        if self._prepared:
            return
        self.netns.create()
        if self.mgmt is not None:
            self.mgmt.create()
        self._prepared = True

    def activate(self) -> None:
        """Start the router process, after its interfaces exist."""
        if self._started:
            return
        self._write_hardware_config()
        self._attach_startup_config()
        self.session.start()
        self._started = True

    def _attach_startup_config(self) -> None:
        """Pass this router's config file to the process at boot, verbatim.

        Python never edits it, prepends mode commands, or pushes lines over a
        session: ``--startup-config`` is the only path from a test to the
        router's configuration.
        """
        if self.session.startup_config is not None:
            return

        path = self._find_config_path()
        if path is not None:
            self.session.startup_config = path

    def start(self) -> int:
        try:
            self.prepare()
            self.activate()
            return 0
        except (VirtualRouterError, netns_mod.NetnsError, RestError) as error:
            self.tgen.set_error(str(error))
            return 1

    def stop(self) -> str:
        self.session.stop()
        if self.mgmt is not None:
            self.mgmt.destroy()
        self.netns.destroy()
        self._started = False
        self._prepared = False
        return ""

    def check_router_running(self) -> str:
        return "" if self.session.is_alive() else "{} is not running".format(self.name)

    def _write_hardware_config(self) -> None:
        """Give the router the veths the topology created for it.

        The router maps ``interface gig N`` to the Nth NIC listed under
        ``Interface.GigabitEthernet`` in its hardware config, so the order of
        ``self.links`` is the order of the logical interfaces.  With no links
        there is nothing to describe and the router's default inventory is
        used.
        """
        if not self.links:
            return
        interfaces = list(dict.fromkeys(self.links.values()))
        path = os.path.join(
            self.tgen.work_dir, "{}-{}-hw.json".format(self.tgen.modname, self.name)
        )
        with open(path, "w") as handle:
            json.dump({"Interface": {"GigabitEthernet": interfaces}}, handle)
        self.session.hardware_config = path

    def runtime_config(self, text: str) -> list[str]:
        """Apply a configuration change after boot; returns refused lines.

        Startup configuration belongs in the router's ``--startup-config``
        file. This is for deliberate late changes (a link flap, a route
        added after a neighbor spoke) and uses the REST API only.
        """
        if not isinstance(self.session, RestRouterSession):
            raise VirtualRouterError(
                "runtime_config requires the REST transport"
            )
        return self.session.load_config(text)

    def _find_config_path(self) -> str | None:
        return self.tgen.find_router_config_path(self.name)

    def vtysh_cmd(
        self,
        command: str,
        isjson: bool = False,
        daemon: str | None = None,
        raises: bool = False,
    ) -> str | dict[str, JsonValue] | textjson.ConfigDict:
        if "\n" in command:
            return self.vtysh_multicmd(command, raises=raises)

        stripped = command.strip()
        if isinstance(self.session, RestRouterSession):
            try:
                if stripped in (
                    "show running-config",
                    "write terminal",
                    "do write terminal",
                ):
                    output = self.session.client.read_config(text=True)
                    return textjson.parse_running_config(output) if isjson else output
                return cast(
                    str | dict[str, JsonValue],
                    self.session.vtysh_cmd(command, isjson=isjson),
                )
            except (RestError, VirtualRouterError) as error:
                if raises:
                    raise
                self.tgen.set_error(str(error))
                return ""

        try:
            output = self.session.cmd(
                "write terminal"
                if stripped in ("show running-config", "do write terminal")
                else command
            )
        except VirtualRouterError as error:
            if raises:
                raise
            self.tgen.set_error(str(error))
            return ""

        if not isjson:
            return output

        if stripped in (
            "show running-config",
            "write terminal",
            "do write terminal",
        ):
            return textjson.parse_running_config(output)

        try:
            result: JsonValue = cast(JsonValue, json.loads(output))
            if isinstance(result, dict):
                return result
            return {}
        except ValueError:
            self.logger.warning(
                "vtysh_cmd: %s: failed to convert json output: %r", self.name, output
            )
            return {}

    def vtysh_multicmd(
        self,
        commands: str | Iterable[str],
        pretty_output: bool = True,
        daemon: str | None = None,
        raises: bool = False,
    ) -> str:
        try:
            return self.session.multicmd(commands)
        except VirtualRouterError as error:
            if raises:
                raise
            self.tgen.set_error(str(error))
            return ""

    def cmd(self, command: str, **kwargs: object) -> str:
        """Run a host shell command inside the router's namespace.

        The router process is not a container, but its namespace is a full
        Linux network namespace, so ``ip``/``ping``/``tcpdump`` and the rest
        of the usual topotest helpers work exactly as they do against FRR.
        """
        if not self.netns.name:
            raise VirtualRouterError("{}: router has no namespace".format(self.name))
        proc = self.netns.exec_(["sh", "-c", command], check=False)
        output = proc.stdout.decode("utf-8", "replace")
        if proc.returncode != 0:
            raise VirtualRouterError(
                "{}: command failed ({}): {}\n{}{}".format(
                    self.name,
                    proc.returncode,
                    command,
                    output,
                    proc.stderr.decode("utf-8", "replace"),
                )
            )
        return output


class TopoFrrPeer(object):
    def __init__(
        self,
        tgen: "Topogen",
        name: str,
        image: str | None = None,
    ) -> None:
        self.tgen: "Topogen" = tgen
        self.name: str = name
        self.logger: "_SimpleLogger" = tgen.logger
        self.peer: FrrContainerPeer = FrrContainerPeer(
            "vr-{}-{}".format(tgen.modname, name),
            image=image or DEFAULT_FRR_IMAGE,
        )
        self.netns: netns_mod.ContainerNetns = netns_mod.ContainerNetns(self.peer)
        self.links: dict[str, str] = {}

    def __str__(self) -> str:
        return "TopoFrrPeer<name={}>".format(self.name)

    def prepare(self) -> None:
        # The container must be running before its network namespace exists
        # for the veth ends the topology moves into it.
        self.peer.start()

    def activate(self) -> None:
        # Nothing to do: the container's daemons are already running.
        pass

    def start(self) -> int:
        try:
            self.prepare()
            self.activate()
            return 0
        except Exception as error:  # noqa: BLE001 - surface any docker/FrrPeerError
            self.tgen.set_error(str(error))
            return 1

    def stop(self) -> str:
        self.peer.stop()
        return ""

    def check_router_running(self) -> str:
        return "" if self.peer.is_alive() else "{} is not running".format(self.name)

    def vtysh_cmd(self, command: str, isjson: bool = False, raises: bool = True) -> str | dict[str, JsonValue]:
        return self.peer.vtysh_cmd(command, isjson=isjson, raises=raises)

    def vtysh_multicmd(self, commands: str | Iterable[str], raises: bool = True) -> str:
        return self.peer.vtysh_multicmd(commands, raises=raises)


DEFAULT_FRR_IMAGE = "frrouting/frr:latest"

Gear: TypeAlias = "TopoRouter | TopoFrrPeer"


_REST_PORTS = itertools.cycle(range(18000, 32001))


class Topogen(object):
    def __init__(
        self,
        topodef: "TopoDef | str | TopoJson",
        modname: str = "unnamed",
        binary: str | None = None,
        transport: str = "rest",
        rest_token: str | None = None,
        rest_timeout: float = 20,
    ) -> None:
        if transport not in ("cli", "rest"):
            raise ValueError("transport must be 'cli' or 'rest'")
        self.modname: str = modname
        self.binary: str = binary or _default_binary()
        self.transport: str = transport
        self.rest_token: str = rest_token or "vrlib-{}".format(os.getpid())
        self.rest_timeout: float = rest_timeout
        self._rest_ports: dict[int, int] = {}
        self.work_dir: str = tempfile.mkdtemp(prefix="vrlib-{}-".format(modname))
        self.errors: str = ""
        self.errorsd: dict[object, str] = {}
        self.gears: dict[str, Gear] = {}
        self.logger: _SimpleLogger = _SimpleLogger(modname)
        self.topo: object | None = None
        self.json_topo: "TopoJson | None" = None
        self._switches: dict[str, list[str]] = {}
        self._veth_links: list[netns_mod.VethLink] = []
        self._explicit_ifnames: dict[tuple[str, str], str] = {}
        self._mgmt_count: int = 0
        self.test_dir: str | None = self._caller_dir()

        if isinstance(topodef, str) or (isinstance(topodef, Mapping) and "routers" in topodef):
            self._init_json_topo(topodef)
        else:
            self._init_topo(cast(TopoDef, topodef))
        set_topogen(self)

    def _init_json_topo(self, topodef: "str | TopoJson") -> None:
        from . import topojson as topojson_mod

        if isinstance(topodef, str):
            with open(topodef) as f:
                parsed: "TopoJson" = json.load(f)
        else:
            parsed = topodef

        self.json_topo = parsed
        topojson_mod.build_topo_from_json(self, parsed)

    def _caller_dir(self) -> str | None:
        for frame in inspect.stack():
            fname = frame.filename
            if fname != __file__ and "vrlib" not in fname:
                return os.path.dirname(os.path.abspath(fname))
        return None

    def _init_topo(self, topodef: TopoDef) -> None:
        names: set[str] = set()
        if isinstance(topodef, Mapping):
            for key, val in topodef.items():
                if isinstance(val, (list, tuple)):
                    # {"s1": ("r1", "r2")}
                    names.update(val)
                    self._switches.setdefault(key, []).extend(val)
                elif isinstance(val, Mapping):
                    # {"r1": {...}} - key itself is a router name
                    names.add(key)
                else:
                    names.add(key)
        elif isinstance(topodef, (list, tuple)):
            names.update(topodef)

        for name in sorted(names):
            _ = self.add_router(name)

    def rest_port_for(self, index: int) -> int:
        if index not in self._rest_ports:
            self._rest_ports[index] = next(_REST_PORTS)
        return self._rest_ports[index]

    def _take_mgmt_index(self) -> int:
        index = self._mgmt_count
        self._mgmt_count += 1
        return index

    def add_router(self, name: str) -> TopoRouter:
        router = TopoRouter(self, name, mgmt_index=self._take_mgmt_index())
        self.gears[name] = router
        return router

    def add_frr_peer(self, name: str, image: str | None = None) -> TopoFrrPeer:
        _ = self._take_mgmt_index()
        peer = TopoFrrPeer(self, name, image=image)
        self.gears[name] = peer
        return peer

    def find_router_config_path(self, name: str) -> str | None:
        """Return ``<test_dir>/<name>.conf`` if the test module has one."""
        if self.test_dir:
            candidate = os.path.join(self.test_dir, name + ".conf")
            if os.path.isfile(candidate):
                return candidate
        return None

    def add_link(
        self,
        node1: str,
        node2: str,
        ifname1: str | None = None,
        ifname2: str | None = None,
        name: str | None = None,
    ) -> None:
        """Add a point-to-point link.

        *name* distinguishes parallel links between the same pair of nodes;
        without it the link key is the node pair, so a second call extends
        (and deduplicates) the first.
        """
        key = name or "__link_{}_{}".format(node1, node2)
        self._switches.setdefault(key, []).extend([node1, node2])
        # Stash any explicit interface names for _wire_links() to prefer.
        if ifname1:
            self._explicit_ifnames[(key, node1, node2)] = ifname1
        if ifname2:
            self._explicit_ifnames[(key, node2, node1)] = ifname2

    def start_topology(self) -> None:
        netns_mod.require_privileges()
        # Namespaces/containers must exist before a veth can be moved into
        # them; router processes must start only after their interfaces do.
        for gear in self.gears.values():
            gear.prepare()
        self._wire_links()
        for gear in self.gears.values():
            gear.activate()

    def _wire_links(self) -> None:
        explicit = self._explicit_ifnames
        counter = itertools.count(0)

        for switch, members in self._switches.items():
            seen: list[str] = []
            for m in members:
                if m not in seen:
                    seen.append(m)

            for r1, r2 in itertools.combinations(seen, 2):
                router1 = self.gears.get(r1)
                router2 = self.gears.get(r2)
                if router1 is None or router2 is None:
                    self.set_error(
                        "link references unknown router(s): {} {}".format(r1, r2)
                    )
                    continue

                idx = next(counter)
                veth_a = "vra{}".format(idx)
                veth_b = "vrb{}".format(idx)
                default1 = "eth-{}".format(r2) if switch.startswith("__link_") else "eth-{}".format(switch)
                default2 = "eth-{}".format(r1) if switch.startswith("__link_") else "eth-{}".format(switch)
                ifname1 = explicit.get((switch, r1, r2), default1)[:15]
                ifname2 = explicit.get((switch, r2, r1), default2)[:15]

                link = netns_mod.VethLink(
                    veth_a, router1.netns, ifname1, veth_b, router2.netns, ifname2
                )
                try:
                    link.create()
                except netns_mod.NetnsError as error:
                    self.set_error(str(error))
                    continue

                self._veth_links.append(link)
                router1.links[r2 if switch.startswith("__link_") else switch] = ifname1
                router2.links[r1 if switch.startswith("__link_") else switch] = ifname2

    def start_router(self, router: Gear | None = None) -> None:
        targets = [router] if router is not None else list(self.gears.values())
        for gear in targets:
            _ = gear.start()

    def stop_topology(self) -> None:
        for link in self._veth_links:
            link.destroy()
        self._veth_links = []
        for gear in self.gears.values():
            _ = gear.stop()

    def routers(self) -> dict[str, TopoRouter]:
        return {name: g for name, g in self.gears.items() if isinstance(g, TopoRouter)}

    def set_error(self, message: str, code: object | None = None) -> None:
        if code is None:
            code = len(self.errorsd)

        self.logger.error(message)
        self.errorsd[code] = message
        self.errors += "{}: {}\n".format(code, message)

    def has_errors(self) -> bool:
        return len(self.errorsd) > 0

    def routers_have_failure(self) -> bool:
        return self.has_errors()

    def cli(self) -> None:
        raise NotImplementedError("interactive CLI attach is not implemented in vrlib")


class _SimpleLogger(object):
    def __init__(self, name: str) -> None:
        self.name: str = name

    def _emit(self, level: str, msg: str, *args: object) -> None:
        try:
            text = msg % args if args else msg
        except Exception:
            text = msg
        print("[vrlib:{}] {}: {}".format(self.name, level, text))

    def debug(self, msg: str, *args: object) -> None:
        self._emit("debug", msg, *args)

    def info(self, msg: str, *args: object) -> None:
        self._emit("info", msg, *args)

    def warning(self, msg: str, *args: object) -> None:
        self._emit("warning", msg, *args)

    def error(self, msg: str, *args: object) -> None:
        self._emit("error", msg, *args)
