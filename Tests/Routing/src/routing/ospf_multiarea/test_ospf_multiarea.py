"""OSPFv2 across areas 0 and 1: r2 is an ABR and must originate inter-area
routes so r1 and r3 reach each other's segments."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_multiarea")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def _has(router, prefix, codes):
    return any(r.get("prefix") == prefix and any(c in r.get("code","") for c in codes) for r in _routes(router))

def _wait(fn):
    end = time.time() + WAIT
    while time.time() < end:
        if fn(): return True
        time.sleep(1)
    return False

def test_adjacencies_full(setup_module):
    tgen = setup_module
    assert _wait(lambda: all(
        any(n.get("state")=="FULL" for n in tgen.gears[nm].vtysh_cmd("show ip ospf neighbor", isjson=True).get("neighbors",[]))
        for nm in ("r1","r2","r3")))

def test_interface_areas(setup_module):
    tgen = setup_module
    r2 = tgen.gears["r2"].vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
    areas = {i["name"]: i["area"] for i in r2}
    assert areas.get("GigabitEthernet 0") == "0.0.0.0"
    assert areas.get("GigabitEthernet 1") in ("0.0.0.1", "0.0.0.1")

def test_abr_reports_router_type(setup_module):
    doc = setup_module.gears["r2"].vtysh_cmd("show ip protocols", isjson=True)
    rows = doc.get("protocols", [])
    assert rows and "ABR" in rows[0].get("router-type", ""), rows

def test_r1_learns_area1_as_inter_area(setup_module):
    tgen = setup_module
    assert _wait(lambda: _has(tgen.gears["r1"], "10.0.1.0/24", ("IA", "O IA", "O"))), _routes(tgen.gears["r1"])
    route = next(r for r in _routes(tgen.gears["r1"]) if r.get("prefix") == "10.0.1.0/24")
    # Inter-area route, not a connected/remote intra-area one.
    assert "IA" in route.get("code", ""), route

def test_r3_learns_area0_as_inter_area(setup_module):
    tgen = setup_module
    assert _wait(lambda: _has(tgen.gears["r3"], "10.0.0.0/24", ("IA", "O IA", "O"))), _routes(tgen.gears["r3"])
    route = next(r for r in _routes(tgen.gears["r3"]) if r.get("prefix") == "10.0.0.0/24")
    assert "IA" in route.get("code", ""), route
