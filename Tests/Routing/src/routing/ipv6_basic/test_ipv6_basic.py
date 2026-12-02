"""IPv6 addressing is applied to the interface."""
import pytest
from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospf6d]

@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ipv6_basic")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()

def test_address_is_assigned(setup_module):
    r1 = setup_module.gears["r1"]
    brief = r1.vtysh_cmd("show ipv6 interface brief")
    assert "2001:db8:1::1" in brief, brief
    assert "ipv6 address 2001:db8:1::1/64" in r1.vtysh_cmd("show running-config")
