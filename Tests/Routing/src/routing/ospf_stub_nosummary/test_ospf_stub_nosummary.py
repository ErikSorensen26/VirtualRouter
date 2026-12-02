"""Totally-stubby area: the ABR sends only the default, no type-3 summaries."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_stub_nosummary")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def test_default_present_summaries_absent(setup_module):
    r3 = setup_module.gears["r3"]
    end = time.time() + WAIT
    while time.time() < end:
        if any(r.get("prefix") == "0.0.0.0/0" for r in _routes(r3)):
            break
        time.sleep(1)
    else:
        pytest.fail("no default route in totally-stubby area: {}".format(_routes(r3)))

    time.sleep(3)  # SPF and LSA throttles are 100 ms or less here, so this is ample
    assert not any(r.get("prefix") == "10.0.0.0/24" for r in _routes(r3)), _routes(r3)
