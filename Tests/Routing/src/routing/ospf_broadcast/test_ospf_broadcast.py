"""OSPFv2 over broadcast segments: DR election, Network-LSAs, and flooding.

All links keep the default broadcast network type.  A chain of three routers
exercises DR/BDR election on both segments, Network-LSA origination by each
DR, and transitive flooding of the far segment's LSAs.
"""
import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_broadcast")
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
    return [r for n in document.get("networks", []) for r in n.get("routes", [])]


def _has_ospf_route(router, prefix):
    return any(
        r.get("code") == "O" and r.get("prefix") == prefix for r in _routes(router)
    )


def _neighbors_full(router):
    document = router.vtysh_cmd("show ip ospf neighbor", isjson=True)
    states = [n.get("state", "") for n in document.get("neighbors", [])]
    return bool(states) and all(state == "FULL" for state in states)


def test_neighbors_full(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        if all(_neighbors_full(tgen.gears[name]) for name in ("r1", "r2", "r3")):
            return
        time.sleep(1)
    pytest.fail(
        "OSPF broadcast neighbors did not all reach FULL:\n"
        + "\n".join(
            "{}: {}".format(name, tgen.gears[name].vtysh_cmd("show ip ospf neighbor"))
            for name in ("r1", "r2", "r3")
        )
    )


def test_dr_elected_on_both_segments(setup_module):
    # With two routers per segment r2 is DR or BDR on both of its segments, and DR on at least one.
    r2 = setup_module.gears["r2"]
    interfaces = r2.vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
    states = [i.get("state") for i in interfaces]
    assert len(states) == 2 and set(states) <= {"dr", "bdr"} and "dr" in states, interfaces


def test_r1_learns_r3_segment(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if _has_ospf_route(r1, "10.0.1.0/24"):
            return
        time.sleep(1)
    pytest.fail("r1 never learned 10.0.1.0/24 over broadcast: {}".format(_routes(r1)))


def test_r3_learns_r1_segment(setup_module):
    r3 = setup_module.gears["r3"]
    end = time.time() + WAIT
    while time.time() < end:
        if _has_ospf_route(r3, "10.0.0.0/24"):
            return
        time.sleep(1)
    pytest.fail("r3 never learned 10.0.0.0/24 over broadcast: {}".format(_routes(r3)))
