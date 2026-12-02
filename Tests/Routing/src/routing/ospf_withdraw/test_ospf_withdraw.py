"""Withdrawing an OSPF interface removes the prefix from remote routers.

r1 -- r2 -- r3, all point-to-point.  r1 learns r3's segment through r2.
Shutting r2's link to r3 (a runtime change over REST, never startup config)
must re-originate r2's Router-LSA, flood it to r1, and make r1 withdraw the
route.
"""
import time

import pytest

from vrlib.topogen import Topogen

pytestmark = [pytest.mark.ospfd]
WAIT = 90


@pytest.fixture(scope="module", autouse=True)
def setup_module():
    tgen = Topogen({"r1": {}, "r2": {}, "r3": {}}, "ospf_withdraw")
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


def _has_ospf_route(router, prefix):
    return any(
        r.get("code") == "O" and r.get("prefix") == prefix for r in _routes(router)
    )


def test_route_exists_before_shutdown(setup_module):
    r1 = setup_module.gears["r1"]
    end = time.time() + WAIT
    while time.time() < end:
        if _has_ospf_route(r1, "10.0.1.0/24"):
            return
        time.sleep(1)
    pytest.fail("r1 never learned 10.0.1.0/24: {}".format(_routes(r1)))


def test_shutdown_withdraws_route(setup_module):
    r1 = setup_module.gears["r1"]
    r2 = setup_module.gears["r2"]

    refused = r2.session.load_config("interface gig 1\n shutdown\n")
    assert not refused, refused

    end = time.time() + WAIT
    while time.time() < end:
        if not _has_ospf_route(r1, "10.0.1.0/24"):
            return
        time.sleep(1)
    pytest.fail(
        "r1 kept 10.0.1.0/24 after r2's interface went down: {}".format(_routes(r1))
    )
