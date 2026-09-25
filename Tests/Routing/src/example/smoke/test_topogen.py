import os

import pytest

from vrlib import netns as netns_mod
from vrlib.topogen import Topogen


def _have_privileges() -> bool:
    try:
        netns_mod.require_privileges()
        return True
    except netns_mod.NetnsError:
        return False


requires_privileges = pytest.mark.skipif(
    not _have_privileges(), reason="needs CAP_NET_ADMIN (run as root)"
)


def _netns_names() -> set:
    proc = netns_mod._run(["ip", "netns", "list"], check=False)
    return {line.split()[0] for line in proc.stdout.decode().splitlines() if line.strip()}


@requires_privileges
def test_single_router_boots_in_its_own_netns():
    tgen = Topogen({"r1": {}}, "vrlib_smoke_single")
    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        r1 = tgen.gears["r1"]
        assert r1.check_router_running() == ""
        assert r1.netns.name in _netns_names()

        r1.vtysh_cmd("hostname smoketest")
        parsed = r1.vtysh_cmd("do write terminal", isjson=True)
        assert parsed.get("hostname") == "smoketest"
    finally:
        tgen.stop_topology()

    assert not r1.session.is_alive()
    assert r1.netns.name not in _netns_names()


@requires_privileges
def test_switch_membership_wires_a_veth_into_each_router():
    tgen = Topogen({"s1": ("r1", "r2")}, "vrlib_smoke_switch")
    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        r1 = tgen.gears["r1"]
        r2 = tgen.gears["r2"]

        assert "s1" in r1.links
        assert "s1" in r2.links

        # Each side's veth end must actually exist inside its own netns.
        proc = r1.netns.exec_(["ip", "-o", "link", "show", r1.links["s1"]], check=False)
        assert proc.returncode == 0, proc.stderr.decode()
    finally:
        tgen.stop_topology()


@requires_privileges
def test_add_link_keys_links_by_peer_name_with_explicit_ifnames():
    tgen = Topogen({"r1": {}, "r2": {}}, "vrlib_smoke_link")
    tgen.add_link("r1", "r2", ifname1="eth-r2", ifname2="eth-r1")
    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        r1 = tgen.gears["r1"]
        r2 = tgen.gears["r2"]
        assert r1.links["r2"] == "eth-r2"
        assert r2.links["r1"] == "eth-r1"
    finally:
        tgen.stop_topology()


@requires_privileges
def test_link_to_an_unknown_router_is_reported_not_raised():
    tgen = Topogen({"r1": {}}, "vrlib_smoke_badlink")
    tgen.add_link("r1", "ghost")
    try:
        tgen.start_topology()
        assert tgen.has_errors()
        assert "unknown" in tgen.errors
    finally:
        tgen.stop_topology()


@requires_privileges
def test_load_frr_config_applies_interfaces_and_is_visible_over_vtysh():
    tgen = Topogen({"r1": {}}, "vrlib_smoke_config")
    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        r1 = tgen.gears["r1"]
        r1.load_frr_config(source="vrr.conf")  # reads r1/vrr.conf next to this module
        assert not tgen.routers_have_failure(), tgen.errors

        running = r1.vtysh_cmd("do write terminal", isjson=True)
        assert running["interface"]["GigabitEthernet 0"]["ip"] == "address 192.168.1.1/24"
    finally:
        tgen.stop_topology()


@requires_privileges
def test_load_frr_config_reports_rejected_lines_as_errors():
    tgen = Topogen({"r1": {}}, "vrlib_smoke_badconfig")
    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        r1 = tgen.gears["r1"]
        r1.load_frr_config(source="bad.conf")  # reads r1/bad.conf: one garbage line
        assert tgen.routers_have_failure()
        assert "frobnicate nonsense" in tgen.errors
    finally:
        tgen.stop_topology()
