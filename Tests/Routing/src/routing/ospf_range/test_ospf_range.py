"""OSPF area range: the ABR advertises one aggregate into area 0 and hides
the more-specific area-1 prefixes."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}, "r4": {}}, "ospf_range")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.add_link("r2", "r4")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def _has(router, prefix):
    return any(r.get("prefix") == prefix for r in _routes(router))

def test_aggregate_reaches_area0(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        route = next((r for r in _routes(r1) if r.get("prefix") == "10.0.0.0/16"), None)
        if route and "IA" in route.get("code", ""):
            return
        time.sleep(1)
    pytest.fail("r1 never received the 10.0.0.0/16 aggregate: {}".format(_routes(r1)))

def test_specific_prefixes_are_suppressed(setup_module):
    time.sleep(3)  # SPF and LSA throttles are 100 ms or less here, so this is ample
    r1 = setup_module.gears["r1"]
    assert not _has(r1, "10.0.1.0/24"), _routes(r1)
    assert not _has(r1, "10.0.2.0/24"), _routes(r1)
