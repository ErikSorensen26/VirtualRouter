"""OSPF interface cost feeds the SPF metric of a learned route."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_cost")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def test_interface_cost_is_applied(setup_module):
    ifaces = setup_module.gears["r1"].vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
    assert ifaces and ifaces[0]["cost"] == 10, ifaces

def test_route_metric_includes_the_configured_cost(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    route = None
    while time.time() < end:
        route = next((r for r in _routes(tgen.gears["r1"]) if r.get("prefix") == "10.0.1.0/24"), None)
        if route and "O" in route.get("code", ""):
            break
        time.sleep(1)
    assert route, _routes(tgen.gears["r1"])
    # r1 cost 10 + r2 cost 1
    assert "/11]" in route.get("distance-metric", "") or "/11" in route.get("distance-metric", ""), route
