"""OSPFv3 forms full adjacencies and installs inter-router IPv6 routes.

r1 -- r2 -- r3 over point-to-point links carrying global /64s plus link-local
addresses; adjacencies run over the link-local addresses as RFC 5340 requires.
r1 must learn r3's segment through r2, and vice versa.
"""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospf6d]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_v3")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _neighbors(router):
    doc = router.vtysh_cmd("show ospfv3 1 neighbors", isjson=True)
    processes = doc.get("processes", []) if isinstance(doc, dict) else []
    # One block per address-family process, each with its own neighbor table.
    return [n for p in processes for n in p.get("neighbors", [])]

def _routes6(router):
    doc = router.vtysh_cmd("show ipv6 route", isjson=True)
    if not isinstance(doc, dict):
        return []
    # The IPv6 route table is a flat "routes" list; accept the v4-style
    # "networks" shape too so the helper survives show-format changes.
    return doc.get("routes") or [
        r for n in doc.get("networks", []) for r in n.get("routes", [])
    ]

def test_interface_attached_with_link_local(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    text = ""
    while time.time() < end:
        text = r1.vtysh_cmd("show ospfv3 1 interfaces")
        if "GigabitEthernet 0" in text and "fe80::1" in text:
            return
        time.sleep(1)
    pytest.fail("the interface never attached with its link-local address: {!r}".format(text))

def test_neighbors_reach_full(setup_module):
    r1, r2, r3 = (setup_module.gears[n] for n in ("r1", "r2", "r3"))
    end = time.time() + WAIT
    while time.time() < end:
        states = [[n.get("state", "") for n in _neighbors(r)] for r in (r1, r2, r3)]
        if all(s and all(x == "FULL" for x in s) for s in states):
            return
        time.sleep(1)
    pytest.fail("OSPFv3 neighbors did not reach FULL: {} {} {}".format(
        _neighbors(r1), _neighbors(r2), _neighbors(r3)))

def test_r1_learns_r3_segment(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        routes = _routes6(r1)
        if any(r.get("code") == "O" and r.get("prefix") == "2001:db8:2::/64" for r in routes):
            return
        time.sleep(1)
    pytest.fail("r1 never installed an O route for 2001:db8:2::/64: {}".format(_routes6(r1)))

def test_r3_learns_r1_segment(setup_module):
    r3 = setup_module.gears["r3"]
    end = time.time() + WAIT
    while time.time() < end:
        routes = _routes6(r3)
        if any(r.get("code") == "O" and r.get("prefix") == "2001:db8:1::/64" for r in routes):
            return
        time.sleep(1)
    pytest.fail("r3 never installed an O route for 2001:db8:1::/64: {}".format(_routes6(r3)))
