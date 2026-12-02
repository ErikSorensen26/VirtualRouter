"""OSPF non-broadcast segment: unicast neighbors from `neighbor` statements."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_nbma")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_nbma_neighbor_forms(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        for name in ("r1", "r2"):
            doc = tgen.gears[name].vtysh_cmd("show ip ospf neighbor", isjson=True)
            if any(n.get("state") == "FULL" for n in doc.get("neighbors", [])):
                iface = tgen.gears[name].vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
                assert iface and iface[0]["network-type"] == "non-broadcast", iface
                return
        time.sleep(1)
    pytest.fail("NBMA adjacency did not form: {} / {}".format(
        tgen.gears["r1"].vtysh_cmd("show ip ospf neighbor"),
        tgen.gears["r2"].vtysh_cmd("show ip ospf neighbor")))
