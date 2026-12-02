"""OSPF passive interface: no hellos, so no adjacency on that link."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_passive")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _active_neighbors(router):
    doc = router.vtysh_cmd("show ip ospf neighbor", isjson=True)
    neighbors = doc.get("neighbors", []) if isinstance(doc, dict) else []
    # This router keeps a DOWN row in the table; a DOWN row is not an adjacency.
    return [n for n in neighbors if n.get("state") != "DOWN"]

def test_no_adjacency_on_passive_interface(setup_module):
    tgen = setup_module
    # The configs use hello 1 and dead 4, so without `passive-interface` the adjacency would be up well within this
    # wait, and any neighbor learned before it would have expired.
    time.sleep(10)
    assert _active_neighbors(tgen.gears["r1"]) == [], tgen.gears["r1"].vtysh_cmd("show ip ospf neighbor")
    assert _active_neighbors(tgen.gears["r2"]) == [], tgen.gears["r2"].vtysh_cmd("show ip ospf neighbor")

def test_passive_interface_is_still_ospf_enabled(setup_module):
    # The interface stays in the OSPF process (it contributes its prefix) but
    # has no peers.
    doc = setup_module.gears["r1"].vtysh_cmd("show ip ospf interface", isjson=True)
    interfaces = doc.get("interfaces", [])
    assert any(i["name"] == "GigabitEthernet 0" and i["peers"] == 0 for i in interfaces), interfaces
