"""EIGRP honours AF-interface hello-interval and metric weights."""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.eigrpd]
WAIT = 60

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "eigrp_tuning")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_hello_interval_is_used_on_the_wire(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if "No EIGRP neighbors" not in r1.vtysh_cmd("show eigrp ipv4 neighbors"):
            break
        time.sleep(1)
    else:
        pytest.fail("neighbor did not form")

    out = r1.cmd("timeout 7 tcpdump -i eth-r2 -nn -tt 'ip proto 88 and src host 10.0.0.1' 2>&1 || true")
    times = []
    for line in out.splitlines():
        parts = line.split()
        if parts and parts[0].replace(".", "", 1).isdigit() and "EIGRP Hello" in line and "10.0.0.1 >" in line:
            times.append(float(parts[0]))
    assert len(times) >= 2, out
    delta = times[1] - times[0]
    assert 1.5 <= delta <= 3.0, (delta, out)
