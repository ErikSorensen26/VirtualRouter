import os

import pytest

from vrlib import textjson
from vrlib.router import VirtualRouterError, VirtualRouterSession

CWD = os.path.dirname(os.path.realpath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(CWD, "..", "..", "..", "..", ".."))
BINARY = os.path.join(REPO_ROOT, "build", "VirtualRouterExec")

requires_binary = pytest.mark.skipif(
    not os.path.isfile(BINARY), reason="build/VirtualRouterExec not built - run cmake --build build"
)


def _session(**kwargs) -> VirtualRouterSession:
    return VirtualRouterSession(BINARY, cwd=os.path.dirname(BINARY), name="probe", **kwargs)


@requires_binary
def test_start_reaches_a_prompt_and_stop_ends_the_process():
    session = _session()
    session.start()
    try:
        assert session.is_alive()
    finally:
        session.stop()

    assert not session.is_alive()


def test_missing_binary_raises_instead_of_hanging():
    session = VirtualRouterSession(
        os.path.join(REPO_ROOT, "build", "not-a-real-binary"), name="probe"
    )
    with pytest.raises(VirtualRouterError):
        session.start()


@requires_binary
def test_cmd_tracks_hostname_changes():
    session = _session()
    session.start()
    try:
        session.cmd("hostname smoketest")
        assert session.hostname == "smoketest"
    finally:
        session.stop()


@requires_binary
def test_running_config_round_trips_through_textjson():
    session = _session()
    session.start()
    try:
        session.cmd("enable")
        session.cmd("configure terminal")
        session.cmd("hostname smoketest")
        session.cmd("interface gig 0")
        session.cmd("ip address 192.168.1.1/24")
        session.cmd("end")

        raw = session.cmd("do write terminal")
        assert "hostname smoketest" in raw

        parsed = textjson.parse_running_config(raw)
        assert parsed.get("hostname") == "smoketest"
        assert parsed["interface"]["GigabitEthernet 0"]["ip"] == "address 192.168.1.1/24"
    finally:
        session.stop()


@requires_binary
def test_multicmd_applies_each_line_in_order():
    session = _session()
    session.start()
    try:
        session.multicmd(["hostname first", "hostname second"])
        assert session.hostname == "second"
    finally:
        session.stop()
