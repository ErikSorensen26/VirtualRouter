"""EIGRP (IPv4 named mode) across two links.

r1 -- r2 -- r3.  Each router's startup config enables EIGRP on its wired
interfaces with ``af-interface``; the test only reads state over the REST API.
r1 and r3 must each learn the far segment through r2 as a D route.
"""

import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.eigrpd]

WAIT_SECONDS = 60


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "eigrp")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()


def _routes(router):
    document = router.vtysh_cmd("show ip route", isjson=True)
    if not isinstance(document, dict):
        return []
    return [
        route
        for network in document.get("networks", [])
        for route in network.get("routes", [])
    ]


def _has_d_route(router, prefix):
    return any(
        route.get("code") == "D" and route.get("prefix") == prefix
        for route in _routes(router)
    )


def _neighbors(router):
    return router.vtysh_cmd("show eigrp ipv4 neighbors")


def test_neighbors_come_up(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        outputs = [_neighbors(tgen.gears[name]) for name in ("r1", "r2", "r3")]
        if all("No EIGRP neighbors" not in out for out in outputs):
            return
        time.sleep(1)
    pytest.fail(
        "EIGRP neighbors did not come up:\n"
        + "\n".join(_neighbors(tgen.gears[n]) for n in ("r1", "r2", "r3"))
    )


def _interfaces_with_one_peer(output):
    lines = [line for line in output.splitlines() if line.startswith("GigabitEthernet")]
    return len(lines) == 2 and all(" 1 " in line or line.rstrip().endswith("1") for line in lines)


def test_r2_runs_eigrp_on_both_links(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    output = ""
    while time.time() < deadline:
        output = tgen.gears["r2"].vtysh_cmd("show eigrp ipv4 interfaces")
        if "GigabitEthernet 0" in output and "GigabitEthernet 1" in output and _interfaces_with_one_peer(output):
            return
        time.sleep(1)
    pytest.fail("r2 did not reach one peer on both interfaces:\n" + output)


def test_r2_topology_holds_both_connected_segments(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    output = ""
    while time.time() < deadline:
        output = tgen.gears["r2"].vtysh_cmd("show eigrp ipv4 topology")
        if "10.0.0.0/24" in output and "10.0.1.0/24" in output:
            return
        time.sleep(1)
    pytest.fail("r2 topology is missing a connected segment:\n" + output)


def test_r1_learns_r3_segment(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        if _has_d_route(tgen.gears["r1"], "10.0.1.0/24"):
            return
        time.sleep(1)
    pytest.fail(
        "r1 never installed a D route for 10.0.1.0/24: {}".format(
            _routes(tgen.gears["r1"])
        )
    )


def test_r3_learns_r1_segment(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        if _has_d_route(tgen.gears["r3"], "10.0.0.0/24"):
            return
        time.sleep(1)
    pytest.fail(
        "r3 never installed a D route for 10.0.0.0/24: {}".format(
            _routes(tgen.gears["r3"])
        )
    )


def test_d_route_has_the_expected_next_hop(setup_module):
    tgen = setup_module
    route = next(
        route
        for route in _routes(tgen.gears["r1"])
        if route.get("code") == "D" and route.get("prefix") == "10.0.1.0/24"
    )
    assert "10.0.0.2" in route.get("via", "")


def _wait_for(predicate, timeout=WAIT_SECONDS):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if predicate():
            return True
        time.sleep(1)
    return False


def test_route_withdraws_and_returns_when_the_link_flaps(setup_module):
    tgen = setup_module
    r1 = tgen.gears["r1"]
    r2 = tgen.gears["r2"]
    prefix = "10.0.1.0/24"

    r2.runtime_config("interface gig 1\n shutdown\n")
    assert _wait_for(lambda: not _has_d_route(r1, prefix)), (
        "r1 kept the D route after r2's link went down: {}".format(_routes(r1))
    )

    r2.runtime_config("interface gig 1\n no shutdown\n")
    assert _wait_for(lambda: _has_d_route(r1, prefix)), (
        "r1 never reinstalled the D route after the link returned: {}".format(
            _routes(r1)
        )
    )
