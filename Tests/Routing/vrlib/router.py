import os
import re
import subprocess
import time

from collections.abc import Iterable
from typing import TextIO
from .netns import NamedNetns, ContainerNetns
from .rest import RestClient, RestError

import pexpect

DEFAULT_HOSTNAME = "router"

# A prompt is "<hostname>[<mode>]{>, #}", optionally followed by the terminal
# style reset the CLI emits and the line ending.  \s* alone is not enough:
# the reset escape sits between the prompt and the end of the buffer.
_PROMPT_SUFFIX_RE = (
    r"[\w.-]*(?:\([\w-]*\))?[#>](?:\x1b\[[0-9;?]*[A-Za-z])*[\s]*$"
)

# The pager VirtualRouter emits on long output (CliSession.cpp, "--More--").
_MORE_RE = r"--More--"

# One-time ANSI clear-screen + terminal-init preamble printed at startup.
_BANNER_RE = r"Initializing Terminal\.\.\.\r*\n"

_ANSI_RE = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")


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
        hardware_config: str | None = None,
    ) -> None:
        self.binary: str = binary
        self.cwd: str | None = cwd
        self.name: str = name
        self.timeout: float = timeout
        self.hostname: str = DEFAULT_HOSTNAME
        self.netns: NamedNetns | ContainerNetns | None = netns
        self.startup_config: str | None = startup_config
        self.hardware_config: str | None = hardware_config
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
        if self.hardware_config is not None:
            argv += ["--hw-config", self.hardware_config]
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

        text: str = _ANSI_RE.sub("", "".join(collected))
        text = re.sub(r"\x1b\[[0-9;?]*$", "", text)  # trailing partial escape
        text = text.replace("\r\r\n", "\n").replace("\r\n", "\n")
        if initial:
            text = re.sub(_BANNER_RE, "", text)
        return text


class RestRouterSession(object):
    """Drive a VirtualRouter through its HTTP API instead of its CLI.

    The router process is started with ``--rest-port`` (and friends) inside
    *netns*, so the API is reached on a management address rather than a
    terminal.  ``cmd``/``vtysh_cmd`` keep the same shape as
    :class:`VirtualRouterSession`, which lets the topology code treat either
    backend alike.
    """

    def __init__(
        self,
        binary: str,
        host: str,
        port: int,
        token: str,
        cwd: str | None = None,
        name: str = "router",
        netns: NamedNetns | ContainerNetns | None = None,
        startup_config: str | None = None,
        running_config: str | None = None,
        hardware_config: str | None = None,
        vrf: str = "",
        timeout: float = 15,
        log_path: str | None = None,
    ) -> None:
        self.binary = binary
        self.host = host
        self.port = port
        self.token = token
        self.cwd = cwd
        self.name = name
        self.netns = netns
        self.startup_config = startup_config
        self.running_config = running_config
        self.hardware_config = hardware_config
        self.vrf = vrf
        self.timeout = timeout
        self.hostname = DEFAULT_HOSTNAME
        self.log_path = log_path or os.path.join(
            cwd or os.getcwd(), "{}.rest.log".format(name)
        )
        self.client = RestClient(host, port, token, timeout=timeout)
        self._process: subprocess.Popen[bytes] | None = None
        self._log: TextIO | None = None

    # LIFECYCLE

    def start(self) -> None:
        if self._process is not None:
            return

        if not os.path.isfile(self.binary):
            raise VirtualRouterError(
                "VirtualRouter binary not found: {}".format(self.binary)
            )

        argv = [self.binary]
        if self.startup_config is not None:
            argv += ["--startup-config", self.startup_config]
        if self.running_config is not None:
            argv += ["--config", self.running_config]
        if self.hardware_config is not None:
            argv += ["--hw-config", self.hardware_config]
        argv += [
            "--rest-port", str(self.port),
            "--rest-bind", self.host,
            "--rest-token", self.token,
        ]
        if self.vrf:
            argv += ["--rest-vrf", self.vrf]

        if self.netns is not None:
            argv = ["ip", "netns", "exec", self.netns.name] + argv

        self._log = open(self.log_path, "wb", buffering=0)
        self._process = subprocess.Popen(
            argv,
            cwd=self.cwd,
            stdin=subprocess.DEVNULL,
            stdout=self._log,
            stderr=subprocess.STDOUT,
        )

        self._wait_ready()

    def stop(self) -> None:
        process = self._process
        self._process = None
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
        if self._log is not None:
            self._log.close()
            self._log = None

    def is_alive(self) -> bool:
        return self._process is not None and self._process.poll() is None

    def _wait_ready(self) -> None:
        deadline = time.time() + self.timeout
        while time.time() < deadline:
            if self._process is not None and self._process.poll() is not None:
                raise VirtualRouterError(
                    "{}: router exited during startup (status {}); log: {}\n{}".format(
                        self.name,
                        self._process.returncode,
                        self.log_path,
                        self._log_tail(),
                    )
                )
            if self.client.is_ready():
                return
            time.sleep(0.1)
        raise VirtualRouterError(
            "{}: REST API never became ready on {}:{}\n{}".format(
                self.name, self.host, self.port, self._log_tail()
            )
        )

    def _log_tail(self, limit: int = 2000) -> str:
        try:
            with open(self.log_path, "rb") as handle:
                data = handle.read()
        except OSError:
            return ""
        return data[-limit:].decode("utf-8", "replace")

    # RUNTIME ACCESS

    def vtysh_cmd(self, command: str, isjson: bool = False) -> object:
        """Run a show or a runtime command over the REST API.

        Shows may run at any time.  Mutating commands are for changes that
        have to happen after the router is already up; startup configuration
        is loaded from ``--startup-config`` and never pushed from Python.
        """
        stripped = command.strip()
        if "\n" in stripped:
            return self.multicmd(stripped)

        if stripped in ("show running-config", "write terminal", "do write terminal"):
            return self.client.read_config(text=not isjson)

        if stripped.startswith("do "):
            stripped = stripped[3:].lstrip()

        words = stripped.split()
        if words and words[0] == "show":
            want_json = isjson
            if len(words) > 1 and words[-1] == "json":
                words = words[:-1]
                want_json = True
            if want_json:
                return self.client.show_json(words[1:])
            return self.client.show_text(words[1:])

        _accepted, output = self.client.cli(stripped)
        return output

    def cmd(self, command: str, timeout: float | None = None):
        del timeout
        line = command.rstrip("\n")
        if "\n" in line:
            return self.multicmd(line)
        _accepted, output = self.client.cli(line)
        return output

    def multicmd(self, commands: str | Iterable[str], timeout: float | None = None):
        del timeout
        if isinstance(commands, str):
            lines = [line for line in commands.splitlines() if line.strip()]
        else:
            lines = [str(line).strip() for line in commands if str(line).strip()]
        return "\n".join(str(self.cmd(line)) for line in lines)

    def load_config(self, text: str) -> list[str]:
        """Apply configuration after boot; returns the lines refused.

        The body is sent verbatim: the router's ConfigLoader enters
        configuration mode itself.  Startup configuration still belongs in
        ``--startup-config``; this is only for later changes.
        """
        _ok, refused = self.client.write_config(text)
        return refused
