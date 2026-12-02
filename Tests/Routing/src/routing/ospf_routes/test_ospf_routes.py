"""OSPFv2 installs a route learned across a second hop.

r1 -- r2 -- r3, all links point-to-point.  Each router's config comes from
``rN.conf`` via ``--startup-config``; the test only reads state over the
REST API.  r1 must learn r3's segment through r2 and vice versa.
"""

import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]

WAIT_SECONDS = 90


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_routes")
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


def _has_ospf_route(router, prefix):
    return any(
        route.get("code") == "O" and route.get("prefix") == prefix
        for route in _routes(router)
    )


def _neighbors_full(router):
    document = router.vtysh_cmd("show ip ospf neighbor", isjson=True)
    states = [n.get("state", "") for n in document.get("neighbors", [])]
    return bool(states) and all(state == "FULL" for state in states)


def test_neighbors_reach_full(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        if all(_neighbors_full(tgen.gears[name]) for name in ("r1", "r2", "r3")):
            return
        time.sleep(1)
    pytest.fail("OSPF neighbors did not all reach FULL")


def test_r1_learns_r3_segment(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        if _has_ospf_route(tgen.gears["r1"], "10.0.1.0/24"):
            return
        time.sleep(1)
    pytest.fail(
        "r1 never installed an O route for 10.0.1.0/24: {}".format(
            _routes(tgen.gears["r1"])
        )
    )


def test_r3_learns_r1_segment(setup_module):
    tgen = setup_module
    deadline = time.time() + WAIT_SECONDS
    while time.time() < deadline:
        if _has_ospf_route(tgen.gears["r3"], "10.0.0.0/24"):
            return
        time.sleep(1)
    pytest.fail(
        "r3 never installed an O route for 10.0.0.0/24: {}".format(
            _routes(tgen.gears["r3"])
        )
    )


def test_ospf_route_points_at_the_next_hop(setup_module):
    tgen = setup_module
    routes = _routes(tgen.gears["r1"])
    route = next(
        r for r in routes
        if r.get("code") == "O" and r.get("prefix") == "10.0.1.0/24"
    )
    assert "10.0.0.2" in route.get("via", "")
