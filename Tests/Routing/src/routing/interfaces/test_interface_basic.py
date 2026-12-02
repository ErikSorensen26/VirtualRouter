"""The interface layer underneath every routing protocol.

Each router starts with its config file (``rN.conf``) through
``--startup-config``; the test never pushes a command.  The only control
channel is the router's REST API, and only for ``show`` reads.

These tests prove the veth named in the hardware config is the interface the
router bound and that the link comes up from the config file alone.
"""

import pytest

from vrlib.topogen import Topogen


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}}, "interfaces")
    tgen.add_link("r1", "r2")
    tgen.start_topology()
    yield tgen
    tgen.stop_topology()


def _ip_interface(tgen, name):
    router = tgen.gears[name]
    output = router.vtysh_cmd("show ip interface")
    return output.splitlines()[0] if output else ""


def test_both_ends_are_physically_up(setup_module):
    tgen = setup_module
    assert "is up, line protocol is up" in _ip_interface(tgen, "r1")
    assert "is up, line protocol is up" in _ip_interface(tgen, "r2")


def test_router_bound_the_veth_the_topology_made(setup_module):
    tgen = setup_module
    for name, peer in (("r1", "r2"), ("r2", "r1")):
        router = tgen.gears[name]
        ifname = router.links[peer]

        shown = router.vtysh_cmd("show interfaces")
        assert "Hardware is Ethernet" in shown

        # What the kernel namespace has must be the MAC the router shows.
        kernel_mac = router.cmd(
            "cat /sys/class/net/{}/address".format(ifname)
        ).strip()
        compact = kernel_mac.replace(":", "")
        dotted = ".".join(compact[i:i + 4] for i in range(0, 12, 4))
        assert dotted in shown.lower(), (dotted, shown)


def test_interface_address_came_from_the_startup_file(setup_module):
    tgen = setup_module
    assert "10.0.0.1/24" in tgen.gears["r1"].vtysh_cmd("show ip interface")
    assert "10.0.0.2/24" in tgen.gears["r2"].vtysh_cmd("show ip interface")
