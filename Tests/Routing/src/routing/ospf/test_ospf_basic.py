"""OSPFv2 adjacency over a point-to-point veth.

Both routers load ``rN.conf`` through ``--startup-config`` at boot. The
test only reads state through the REST API; it never configures the router.
"""

import functools

import pytest

from vrlib.topogen import Topogen
from vrlib.topotest import run_and_expect

pytestmark = [pytest.mark.ospfd]


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "ospf")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()


def _neighbor_states(router):
    document = router.vtysh_cmd("show ip ospf neighbor", isjson=True)
    if not isinstance(document, dict):
        return []
    return sorted(
        neighbor.get("state", "") for neighbor in document.get("neighbors", [])
    )


def test_adjacency_reaches_full(setup_module):
    tgen = setup_module
    for name in ("r1", "r2"):
        ok, result = run_and_expect(
            functools.partial(_neighbor_states, tgen.gears[name]),
            ["FULL"],
            count=60,
            wait=1,
        )
        assert ok, "{}: neighbors never reached FULL: {}".format(name, result)


def test_neighbor_identity_and_interface(setup_module):
    document = setup_module.gears["r1"].vtysh_cmd(
        "show ip ospf neighbor", isjson=True
    )
    neighbors = document.get("neighbors", [])
    assert neighbors, document

    neighbor = neighbors[0]
    assert neighbor["router-id"] == "2.2.2.2"
    assert neighbor["address"] == "10.0.0.2"
    assert neighbor["interface"] == "GigabitEthernet 0"
    assert neighbor["area"] == "0.0.0.0"


def test_ospf_interface_is_up_in_area_zero(setup_module):
    document = setup_module.gears["r1"].vtysh_cmd(
        "show ip ospf interface", isjson=True
    )
    interfaces = document.get("interfaces", [])
    assert interfaces, document

    interface = interfaces[0]
    assert interface["name"] == "GigabitEthernet 0"
    assert interface["address"] == "10.0.0.1/24"
    assert interface["area"] == "0.0.0.0"
    assert interface["peers"] == 1
