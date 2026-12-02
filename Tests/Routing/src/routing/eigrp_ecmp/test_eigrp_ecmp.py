"""EIGRP installs equal-cost successors on parallel links."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.eigrpd]
WAIT = 90

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "eigrp_ecmp")
    tgen.add_link("r1", "r2", name="l1")
    tgen.add_link("r1", "r2", name="l2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_topology_reports_two_successors(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    text = ""
    while time.time() < end:
        text = r1.vtysh_cmd("show eigrp ipv4 topology")
        if "10.0.2.0/24" in text and "2 successors" in text.split("10.0.2.0/24")[1][:160]:
            return
        time.sleep(1)
    pytest.fail("r1 never reached two successors for 10.0.2.0/24: {!r}".format(text))

def test_route_has_two_next_hops(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    text = ""
    while time.time() < end:
        text = r1.vtysh_cmd("show ip route")
        if "D    10.0.2.0/24" in text:
            block = text.split("D    10.0.2.0/24")[1].split("\n\n")[0]
            # Two successor lines mention the two connected neighbours.
            if "10.0.0.2" in block and "10.0.1.2" in block:
                return
        time.sleep(1)
    pytest.fail("r1 never installed both next hops for 10.0.2.0/24: {!r}".format(text))
