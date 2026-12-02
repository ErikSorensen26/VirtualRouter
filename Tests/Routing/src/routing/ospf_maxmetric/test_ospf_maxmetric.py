"""OSPF max-metric router-lsa summary-lsa raises inter-area distances."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_maxmetric")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def test_inter_area_metric_is_max(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        route = next((r for r in _routes(r1) if r.get("prefix") == "10.0.1.0/24" and "IA" in r.get("code", "")), None)
        if route:
            metric = route.get("distance-metric", "")
            value = metric.split("/")[-1].rstrip("]") if "/" in metric else ""
            assert value.isdigit() and int(value) >= 16711680, route
            return
        time.sleep(1)
    pytest.fail("no inter-area route to check: {}".format(_routes(r1)))
