"""OSPF maximum-paths limits equal-cost next hops."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_maxpaths")
    tgen.add_link("r1", "r2", name="l1")
    tgen.add_link("r1", "r2", name="l2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _block(router):
    text = router.vtysh_cmd("show ip route")
    if "O    10.0.2.0/24" not in text:
        return ""
    return text.split("O    10.0.2.0/24")[1].split("\n\n")[0]

def test_maximum_paths_one_keeps_a_single_next_hop(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        block = _block(tgen.gears["r1"])
        if "via " in block:
            assert block.count("via ") == 1, block
            return
        time.sleep(1)
    pytest.fail("no OSPF route was installed: {!r}".format(_block(tgen.gears["r1"])))
