"""OSPFv3 multi-area: the ABR advertises one area's prefixes into the other.

r1 (area 0) -- r2 (ABR) -- r3 (area 1).  r1 must learn r3's /64 as an
inter-area (``OI``) route and r3 must learn r1's /64 the same way.
"""
import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospf6d]
WAIT = 90


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_v3_multiarea")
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
    return doc.get("routes") or [
        r for n in doc.get("networks", []) for r in n.get("routes", [])
    ]


def _has_route(router, code, prefix):
    return any(
        r.get("code") == code and r.get("prefix") == prefix
        for r in _routes6(router)
    )


def test_neighbors_full(setup_module):
    r1, r2, r3 = (setup_module.gears[n] for n in ("r1", "r2", "r3"))
    end = time.time() + WAIT
    while time.time() < end:
        states = [[n.get("state", "") for n in _neighbors(r)] for r in (r1, r2, r3)]
        if all(s and all(x == "FULL" for x in s) for s in states):
            return
        time.sleep(1)
    pytest.fail("OSPFv3 neighbors did not reach FULL: {} {} {}".format(
        _neighbors(r1), _neighbors(r2), _neighbors(r3)))


def test_r1_learns_area1_as_inter_area(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if _has_route(r1, "OI", "2001:db8:20::/64"):
            return
        time.sleep(1)
    pytest.fail("r1 never installed an OI route for 2001:db8:20::/64: {}".format(
        _routes6(r1)))


def test_r3_learns_area0_as_inter_area(setup_module):
    r3 = setup_module.gears["r3"]
    end = time.time() + WAIT
    while time.time() < end:
        if _has_route(r3, "OI", "2001:db8:10::/64"):
            return
        time.sleep(1)
    pytest.fail("r3 never installed an OI route for 2001:db8:10::/64: {}".format(
        _routes6(r3)))
