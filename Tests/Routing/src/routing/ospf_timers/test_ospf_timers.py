"""OSPF hello/dead intervals are applied and used on the wire."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 60

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf_timers")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_adjacency_with_custom_timers(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        doc = r1.vtysh_cmd("show ip ospf neighbor", isjson=True)
        if any(n.get("state") == "FULL" for n in doc.get("neighbors", [])):
            return
        time.sleep(1)
    pytest.fail("adjacency with hello=2 dead=8 did not form")

def test_hello_carries_the_configured_timers(setup_module):
    r1 = setup_module.gears["r1"]
    # Only a Hello (OSPF packet type 1) says what the timers are, and starting the capture can be slow on a busy host.
    out = r1.cmd("timeout 20 tcpdump -i eth-r2 -nn -v -c 1 'ip proto 89 and ip[21] = 1' 2>&1 || true")
    assert "Hello Timer 2s" in out, out
    assert "Dead Timer 8s" in out, out
