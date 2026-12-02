"""OSPF stub area: no externals, and the ABR injects a default route."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_stub")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def _wait(fn):
    end = time.time() + WAIT
    while time.time() < end:
        if fn(): return True
        time.sleep(1)
    return False

def test_stub_area_gets_default_route(setup_module):
    r3 = setup_module.gears["r3"]
    assert _wait(lambda: any(
        r.get("prefix") == "0.0.0.0/0" and "IA" in r.get("code", "")
        for r in _routes(r3))), _routes(r3)

def test_stub_area_still_gets_inter_area_prefixes(setup_module):
    tgen = setup_module
    assert _wait(lambda: any(
        r.get("prefix") == "10.0.0.0/24" and "IA" in r.get("code", "")
        for r in _routes(tgen.gears["r3"]))), _routes(tgen.gears["r3"])
    assert _wait(lambda: any(
        r.get("prefix") == "10.0.1.0/24" and "IA" in r.get("code", "")
        for r in _routes(tgen.gears["r1"]))), _routes(tgen.gears["r1"])
