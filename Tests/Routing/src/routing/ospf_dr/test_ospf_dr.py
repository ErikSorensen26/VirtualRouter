"""OSPF DR/BDR election on a broadcast segment follows interface priority."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 60

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_dr")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _interfaces(router):
    return router.vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])

def _wait_full(tgen):
    end = time.time() + WAIT
    while time.time() < end:
        if all(any(n.get("state") == "FULL" for n in tgen.gears[name].vtysh_cmd("show ip ospf neighbor", isjson=True).get("neighbors", [])) for name in ("r1", "r2")):
            return True
        time.sleep(1)
    return False

def test_higher_priority_becomes_dr(setup_module):
    tgen = setup_module
    assert _wait_full(tgen), "adjacency did not reach FULL"
    end = time.time() + WAIT
    while time.time() < end:
        r1 = _interfaces(tgen.gears["r1"])
        r2 = _interfaces(tgen.gears["r2"])
        if r1 and r2 and r1[0]["state"] == "dr" and r2[0]["state"] == "bdr":
            return
        time.sleep(1)
    pytest.fail("election did not settle: r1={} r2={}".format(
        _interfaces(tgen.gears["r1"]), _interfaces(tgen.gears["r2"])))

def test_priorities_are_advertised(setup_module):
    tgen = setup_module
    assert _interfaces(tgen.gears["r1"])[0]["priority"] == 100
    assert _interfaces(tgen.gears["r2"])[0]["priority"] == 1
