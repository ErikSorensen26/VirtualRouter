"""HTTP/REST control plane for a VirtualRouter instance.

The router serves a small JSON API from its own process (``--rest-port``):

* ``GET  /v1/show/<words...>``  run ``show <words>``; JSON by default, text
  when the request asks for ``text/plain``.
* ``GET  /v1/config``           the running configuration.
* ``POST /v1/config``           apply config lines.
* ``POST /v1/cli``              run one command line.

Every request needs ``Authorization: Bearer <token>``.

This module is deliberately transport-only: it knows nothing about network
namespaces or how the router was started.  ``router.RestRouterSession`` owns
the process lifecycle and hands a :class:`RestClient` to callers.
"""

from __future__ import annotations

import http.client
import json
import urllib.parse
from dataclasses import dataclass, field
from typing import Any, TypeAlias

JsonValue: TypeAlias = (
    None | bool | int | float | str | list["JsonValue"] | dict[str, "JsonValue"]
)


class RestError(Exception):
    """A REST request failed (connection error, bad status or bad JSON)."""


@dataclass
class RestResponse:
    status: int
    body: str
    headers: dict[str, str] = field(default_factory=dict)

    def json(self) -> JsonValue:
        try:
            return json.loads(self.body)
        except ValueError as error:
            raise RestError(
                "response body is not JSON (status {}): {!r}".format(
                    self.status, self.body[:200]
                )
            ) from error


class RestClient:
    """A minimal blocking HTTP/1.1 client for the router's REST API."""

    def __init__(
        self,
        host: str,
        port: int,
        token: str,
        timeout: float = 10.0,
    ) -> None:
        self.host = host
        self.port = port
        self.token = token
        self.timeout = timeout

    # LOW LEVEL

    def request(
        self,
        method: str,
        path: str,
        body: str | bytes | None = None,
        accept: str = "application/json",
        headers: dict[str, str] | None = None,
    ) -> RestResponse:
        if isinstance(body, str):
            body = body.encode()

        request_headers = {
            "Authorization": "Bearer {}".format(self.token),
            "Accept": accept,
            "Connection": "close",
        }
        if headers:
            request_headers.update(headers)
        if body is not None:
            request_headers["Content-Type"] = "application/json"

        connection = http.client.HTTPConnection(
            self.host, self.port, timeout=self.timeout
        )
        try:
            connection.request(method, path, body=body, headers=request_headers)
            response = connection.getresponse()
            raw = response.read().decode("utf-8", "replace")
            return RestResponse(
                status=response.status,
                body=raw,
                headers={k.lower(): v for k, v in response.getheaders()},
            )
        except (OSError, http.client.HTTPException) as error:
            raise RestError(
                "{} http://{}:{}{} failed: {}".format(
                    method, self.host, self.port, path, error
                )
            ) from error
        finally:
            connection.close()

    # API CALLS

    def show(self, words: list[str], text: bool = False) -> RestResponse:
        """Run ``show <words>``; JSON unless *text* is true."""
        if not words:
            raise RestError("show needs at least one word")
        encoded = "/".join(urllib.parse.quote(word, safe="") for word in words)
        return self.request(
            "GET",
            "/v1/show/{}".format(encoded),
            accept="text/plain" if text else "application/json",
        )

    def show_json(self, words: list[str]) -> JsonValue:
        response = self.show(words, text=False)
        if response.status != 200:
            raise RestError(
                "show {} failed with HTTP {}: {}".format(
                    " ".join(words), response.status, response.body.strip()
                )
            )
        return response.json()

    def show_text(self, words: list[str]) -> str:
        response = self.show(words, text=True)
        if response.status != 200:
            raise RestError(
                "show {} failed with HTTP {}: {}".format(
                    " ".join(words), response.status, response.body.strip()
                )
            )
        return response.body

    def read_config(self, text: bool = True) -> str:
        response = self.request(
            "GET",
            "/v1/config",
            accept="text/plain" if text else "application/json",
        )
        if response.status != 200:
            raise RestError(
                "GET /v1/config failed with HTTP {}: {}".format(
                    response.status, response.body.strip()
                )
            )
        if text:
            return response.body
        document = response.json()
        if not isinstance(document, dict):
            raise RestError("GET /v1/config returned a non-object document")
        return str(document.get("config", ""))

    def write_config(self, lines: str) -> tuple[bool, list[str]]:
        """Apply config *after* boot; returns ``(ok, refused_lines)``.

        This is for runtime changes only.  Startup configuration belongs in
        the router's ``--startup-config`` file, never here.
        """
        response = self.request("POST", "/v1/config", body=lines)
        try:
            document = response.json()
        except RestError:
            document = {}
        if not isinstance(document, dict):
            document = {}

        failed = document.get("failed", [])
        refused = [str(line) for line in failed] if isinstance(failed, list) else []

        if response.status in (200, 422):
            return bool(document.get("ok", response.status == 200)), refused

        raise RestError(
            "POST /v1/config failed with HTTP {}: {}".format(
                response.status, response.body.strip()
            )
        )

    def cli(self, command: str) -> tuple[bool, str]:
        """Run one command after boot; returns ``(accepted, output)``.

        Shows and runtime/delayed commands are allowed.  Startup
        configuration must come from ``--startup-config`` instead.
        """
        response = self.request(
            "POST", "/v1/cli", body=json.dumps({"command": command})
        )
        if response.status != 200:
            raise RestError(
                "POST /v1/cli failed with HTTP {}: {}".format(
                    response.status, response.body.strip()
                )
            )
        document = response.json()
        if not isinstance(document, dict):
            raise RestError("POST /v1/cli returned a non-object document")
        return bool(document.get("ok", False)), str(document.get("output", ""))

    def is_ready(self) -> bool:
        try:
            response = self.show(["version"])
        except RestError:
            return False
        return response.status == 200
