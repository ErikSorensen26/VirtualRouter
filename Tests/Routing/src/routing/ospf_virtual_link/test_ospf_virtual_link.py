"""Virtual link: a backbone adjacency tunnelled through a transit area.

r1 is attached to area 0 only logically: its physical link to r2 is in area 1.
`area 1 virtual-link` on both r1 and r2 builds an area-0 adjacency between
them over that transit area, so r1 must see r2 as a FULL backbone neighbor
and learn r3's area-0 segment as an intra-area (O) route.
"""
import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_virtual_link")
    tgen.add_link("r1", "r2")
    tgen.add_link("r2", "r3")
    tgen.start_topology()
    assert not tgen.routers_have_failure(), tgen.errors
    yield tgen
    tgen.stop_topology()


def _routes(router):
    document = router.vtysh_cmd("show ip route", isjson=True)
    if not isinstance(document, dict):
        return []
    return [r for n in document.get("networks", []) for r in n.get("routes", [])]


def _virtual_neighbor_full(router):
    text = router.vtysh_cmd("show ip ospf neighbor")
    return any(
        "2.2.2.2" in line and "FULL" in line and "virtual" in line.lower()
        for line in text.splitlines()
    )


def test_virtual_link_neighbor_full(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if _virtual_neighbor_full(r1):
            return
        time.sleep(1)
    pytest.fail(
        "r1 never formed a FULL virtual-link adjacency with 2.2.2.2:\n{}".format(
            r1.vtysh_cmd("show ip ospf neighbor")
        )
    )


def test_route_is_intra_area_over_virtual_link(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if any(
            r.get("code") == "O" and r.get("prefix") == "10.0.1.0/24"
            for r in _routes(r1)
        ):
            return
        time.sleep(1)
    pytest.fail(
        "r1 did not install 10.0.1.0/24 as an intra-area route over the virtual link: {}".format(
            _routes(r1)
        )
    )
