import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.eigrpd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "eigrp_maxpaths")
    tgen.add_link("r1", "r2", name="l1")
    tgen.add_link("r1", "r2", name="l2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _successors(router):
    text = router.vtysh_cmd("show eigrp ipv4 topology")
    if "10.0.2.0/24" not in text: return None
    block = text.split("10.0.2.0/24")[1][:200]
    for n in range(1, 5):
        if f"{n} successors" in block: return n
    return None

def test_successor_count(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        n = _successors(r1)
        if n is not None:
            assert n == 1, r1.vtysh_cmd("show eigrp ipv4 topology")
            return
        time.sleep(1)
    pytest.fail("no topology entry for 10.0.2.0/24")
