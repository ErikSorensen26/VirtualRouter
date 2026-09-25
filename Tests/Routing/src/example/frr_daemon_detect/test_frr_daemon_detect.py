import sys
import time

import pytest

from vrlib import netns as netns_mod
from vrlib.frrpeer import KNOWN_DAEMONS
from vrlib.topogen import Topogen


def _have_privileges() -> bool:
    try:
        netns_mod.require_privileges()
        return True
    except netns_mod.NetnsError:
        return False


def _have_docker() -> bool:
    import subprocess

    try:
        proc = subprocess.run(
            ["docker", "info"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL
        )
        return proc.returncode == 0
    except FileNotFoundError:
        return False


requires_privileges = pytest.mark.skipif(
    not _have_privileges(), reason="needs CAP_NET_ADMIN (run as root)"
)
requires_docker = pytest.mark.skipif(
    not _have_docker(), reason="needs a working docker daemon"
)


def _running_daemons(frr1) -> set:
    out = frr1.peer.exec_(["ps", "-eo", "comm"], check=False)
    running = {line.strip() for line in out.splitlines()}
    return running & set(KNOWN_DAEMONS)


def _wait_for_daemons(frr1, expected: set, timeout: float = 15) -> set:
    deadline = time.time() + timeout
    seen = _running_daemons(frr1)
    while seen != expected and time.time() < deadline:
        time.sleep(0.5)
        seen = _running_daemons(frr1)
    return seen


@requires_privileges
@requires_docker
def test_frr_peer_detects_daemons_from_its_own_config():
    # One VirtualRouter router, one real-FRR container, linked directly.
    topodef = {"r1": {}}
    tgen = Topogen(topodef, "frr_daemon_detect")

    # No daemons=(...) passed anywhere - frr1 figures out bgpd on its own
    # once its frr.conf (with a "router bgp" section) is loaded below.
    frr1 = tgen.add_frr_peer("frr1")
    tgen.add_link("r1", "frr1", ifname1="eth-frr1", ifname2="eth-r1")

    try:
        tgen.start_topology()
        assert not tgen.routers_have_failure(), tgen.errors

        before = _wait_for_daemons(frr1, {"zebra", "staticd"})
        assert before == {"zebra", "staticd"}, (
            "expected only the always-on defaults before any config was loaded, got %r"
            "\n--- ps -eo comm ---\n%s"
            % (before, frr1.peer.exec_(["ps", "-eo", "comm"], check=False))
        )

        frr1.load_frr_config()  # reads frr1/frr.conf next to this test module

        after = _wait_for_daemons(frr1, {"zebra", "staticd", "bgpd"})
        assert "bgpd" in after, "bgpd was not enabled from the config's 'router bgp' section"
        assert "ospfd" not in after, "ospfd should stay off - nothing in frr.conf asked for it"

        # And prove it's real: bgpd actually took the config, over vtysh.
        running_config = frr1.vtysh_cmd("show running-config")
        assert "router bgp 65002" in running_config, "bgpd did not load the pushed config"

        # r1 (VirtualRouter) never had any daemon concept and is untouched
        # by any of this - it's independent of frr1's daemon set by
        # construction.
        r1 = tgen.gears["r1"]
        r1.vtysh_cmd("hostname r1-smoketest")
        assert "r1-smoketest" in r1.vtysh_cmd("do write terminal")
    finally:
        tgen.stop_topology()


if __name__ == "__main__":
    sys.exit(pytest.main([__file__, "-s"]))
