"""OSPF point-to-multipoint network type forms an adjacency."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 60

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_p2mp")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_p2mp_adjacency(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        doc = tgen.gears["r1"].vtysh_cmd("show ip ospf neighbor", isjson=True)
        if any(n.get("state") == "FULL" for n in doc.get("neighbors", [])):
            iface = tgen.gears["r1"].vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
            assert iface[0]["network-type"] in ("point-to-multipoint", "point-to-multipoint-broadcast"), iface
            return
        time.sleep(1)
    pytest.fail("p2mp adjacency did not reach FULL")
