"""EIGRP receive-only stub: adjacency forms but it advertises no prefixes.

r1 -- r2 -- r3(stub) -- r4.  r2 must not learn r3-r4's 10.0.2.0/24 from the
stub, even though the adjacency is up.
"""
import time
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.eigrpd]
WAIT = 60

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}, "r4": {}}, "eigrp_stub")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.add_link("r3", "r4")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def _routes(router):
    doc = router.vtysh_cmd("show ip route", isjson=True)
    return [r for n in doc.get("networks", []) for r in n.get("routes", [])] if isinstance(doc, dict) else []

def _has_d(router, prefix):
    return any(r.get("code") == "D" and r.get("prefix") == prefix for r in _routes(router))

def test_stub_advertises_nothing(setup_module):
    tgen = setup_module
    end = time.time() + WAIT
    while time.time() < end:
        if "No EIGRP neighbors" not in tgen.gears["r2"].vtysh_cmd("show eigrp ipv4 neighbors"):
            break
        time.sleep(1)
    else:
        pytest.fail("r2 never saw the stub neighbor")

    # Hellos are every second here, so routes the stub did advertise would be installed by now.
    time.sleep(5)
    assert not _has_d(tgen.gears["r2"], "10.0.2.0/24"), (
        "receive-only stub advertised r3-r4's prefix to r2: {}".format(_routes(tgen.gears["r2"]))
    )
    assert not _has_d(tgen.gears["r1"], "10.0.2.0/24"), _routes(tgen.gears["r1"])
