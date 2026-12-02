"""Moves the commands that run tests into the Docker container; collecting stays on the host, as it needs no root."""
from __future__ import annotations

import os

RUN_COMMANDS = ("run", "run-interactive", "run-passthrough")


def hand_off(arguments: list[str]) -> None:
    """Replaces this process with run-tests.sh when `arguments` would run tests on the host; returns otherwise."""
    if os.environ.get("VR_IN_CONTAINER") or not arguments or arguments[0] not in RUN_COMMANDS:
        return

    here = os.path.dirname(os.path.abspath(__file__))
    script = os.path.join(here, "..", "run-tests.sh")
    os.execv(script, [script, "--backend", *arguments])
