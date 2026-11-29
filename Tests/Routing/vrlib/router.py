import os
import re
import time

from collections.abc import Iterable
from typing import TextIO
from .netns import NamedNetns, ContainerNetns

import pexpect

DEFAULT_HOSTNAME = "router"

# Terminal control sequences; the router colours its output, so one can follow the prompt.
_ANSI_RE = r"\x1b\[[0-9;?]*[A-Za-z]"

_PROMPT_SUFFIX_RE = r"[\w.-]*(?:\([\w-]*\))?[#>](?:\s|" + _ANSI_RE + r")*$"

# The pager VirtualRouter emits on long output (CliSession.cpp, "--More--").
_MORE_RE = r"--More--"

# One-time ANSI clear-screen + terminal-init preamble printed at startup.
_BANNER_RE = r"Initializing Terminal\.\.\.\r?\n"


# Unrecoverable driver errors (process died, prompt never seen).
class VirtualRouterError(Exception):
    pass


class VirtualRouterSession(object):
    def __init__(
        self,
        binary: str,
        cwd: str | None = None,
        name: str = "router",
        logfile: TextIO | None = None,
        timeout: float = 10,
        netns: NamedNetns | ContainerNetns | None = None,
        startup_config: str | None = None,
    ) -> None:
        self.binary: str = binary
        self.cwd: str | None = cwd
        self.name: str = name
        self.timeout: float = timeout
        self.hostname: str = DEFAULT_HOSTNAME
        self.netns: NamedNetns | ContainerNetns | None = netns
        self.startup_config: str | None = startup_config
        self._child: pexpect.spawn[str] | None = None
        self._logfile: TextIO | None = logfile

    def start(self) -> None:
        if self._child is not None:
            return

        if not os.path.isfile(self.binary):
            raise VirtualRouterError(
                "VirtualRouter binary not found: {}".format(self.binary)
            )

        if self.startup_config is not None and not os.path.isfile(self.startup_config):
            raise VirtualRouterError(
                "startup config file not found: {}".format(self.startup_config)
            )

        argv = [self.binary]
        if self.startup_config is not None:
            argv += ["--startup-config", self.startup_config]
        if self.netns is not None:
            argv = ["ip", "netns", "exec", self.netns.name] + argv

        child: pexpect.spawn[str] = pexpect.spawn(
            argv[0],
            args=argv[1:],
            cwd=self.cwd,
            timeout=self.timeout,
            encoding="utf-8",
            codec_errors="replace",
        )

        if self._logfile is not None:
            child.logfile = self._logfile
        self._child = child

        self._wait_prompt(initial=True)

    def stop(self) -> None:
        if self._child is None:
            return
        try:
            if self._child.isalive():
                self._child.sendline("end")
                self._child.sendline("exit")
                self._child.close(force=True)
        finally:
            self._child = None

    def is_alive(self) -> bool:
        return self._child is not None and self._child.isalive()

    # COMMAND EXECUTION

    def cmd(self, command: str, timeout: float | None = None):
        if self._child is None:
            self.start()

        assert self._child is not None
        line = command.rstrip("\n")
        self._child.sendline(line)
        output = self._wait_prompt(timeout=timeout)

        text: str = output
        if text.startswith(line):
            text = text[len(line):]
        text = text.lstrip("\r\n")

        self._maybe_update_hostname(line)
        return text

    def multicmd(self, commands: str | Iterable[str], timeout: float | None = None):
        lines: list[str]
        if isinstance(commands, str):
            lines = [l for l in commands.splitlines() if l.strip() != ""]
        else:
            lines = list(commands)

        chunks: list[str] = []
        for line in lines:
            chunks.append(self.cmd(line, timeout=timeout))
        return "\n".join(chunks)

    # INTERNALS

    def _prompt_re(self) -> re.Pattern[str]:
        return re.compile(_PROMPT_SUFFIX_RE)

    def _maybe_update_hostname(self, line: str) -> None:
        match: re.Match[str] | None = re.match(r"\s*hostname\s+(\S+)", line)

        if match is not None:
            self.hostname = match.group(1)

    def _wait_prompt(self, timeout: float | None = None, initial: bool = False):
        effective_timeout: float = (self.timeout if timeout is None else timeout)
        collected: list[str] = []
        deadline: float = time.time() + effective_timeout

        while True:
            remaining: float = max(0.0, deadline - time.time())
            assert self._child is not None
            index = self._child.expect(
                [_MORE_RE, self._prompt_re(), pexpect.EOF, pexpect.TIMEOUT],
                timeout=remaining,
            )

            collected.append(str(self._child.before))

            if index == 0:
                _ = self._child.send(" ")
                continue
            if index == 1:
                break
            if index == 2:
                raise VirtualRouterError(
                    "{}: process exited unexpectedly".format(self.name)
                )
            raise VirtualRouterError(
                "{}: timed out waiting for prompt after {}s".format(
                    self.name, timeout
                )
            )

        text: str = "".join(collected)
        text = re.sub(_ANSI_RE, "", text)
        if initial:
            text = re.sub(_BANNER_RE, "", text)
        return text
