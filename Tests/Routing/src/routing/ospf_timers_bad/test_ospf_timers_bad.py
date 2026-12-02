"""OSPF rejects a neighbor whose Hello/dead timers differ."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_timers_bad")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_mismatched_timers_do_not_form(setup_module):
    # r1 uses 2/8 and r2 1/4: matching timers this short would reach FULL well within the wait.
    time.sleep(10)
    for name in ("r1", "r2"):
        doc = setup_module.gears[name].vtysh_cmd("show ip ospf neighbor", isjson=True)
        assert not any(n.get("state") == "FULL" for n in doc.get("neighbors", [])), setup_module.gears[name].vtysh_cmd("show ip ospf neighbor")
