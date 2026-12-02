"""OSPF installs both equal-cost next hops on parallel links."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_ecmp")
    tgen.add_link("r1", "r2", name="l1")
    tgen.add_link("r1", "r2", name="l2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _route_block(router, prefix="10.0.2.0/24"):
    text = router.vtysh_cmd("show ip route")
    if "O    10.0.2.0/24" not in text:
        return ""
    return text.split("O    10.0.2.0/24")[1].split("\n\n")[0]

def test_both_parallel_links_are_in_ospf(setup_module):
    end = time.time() + WAIT
    interfaces = []
    while time.time() < end:
        interfaces = setup_module.gears["r1"].vtysh_cmd("show ip ospf interface", isjson=True).get("interfaces", [])
        if len(interfaces) == 2 and all(i["peers"] == 1 for i in interfaces):
            return
        time.sleep(1)
    pytest.fail("both parallel links did not reach one peer each: {!r}".format(interfaces))

def test_route_has_two_equal_cost_next_hops(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        block = _route_block(tgen.gears["r1"])
        if "via 10.0.0.2" in block and "via 10.0.1.2" in block:
            assert block.count("via ") == 2, block
            return
        time.sleep(1)
    pytest.fail("route did not install both next hops: {!r}".format(_route_block(tgen.gears["r1"])))
