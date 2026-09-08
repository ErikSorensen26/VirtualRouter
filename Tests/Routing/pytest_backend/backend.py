from __future__ import annotations

import argparse
import contextlib
import io
import json
import os
import random
import sys
from dataclasses import asdict, dataclass
from typing import cast

import pytest

@dataclass
class TestItem:
    nodeid: str
    when: str
    duration: float
    longrepr: str | None
    location: str
    parent: str | None
    ...

@dataclass
class TestInfo:
    node_id: str
    name: str
    file: str
    function_name: str
    class_name: str | None
    line: int
    keywords: list[str]
    markers: list[str]

@dataclass
class TestResult:
    test: TestInfo
    status: str
    duration: float
    stdout: str
    stderr: str
    longrepr: str

class Plugin:
    def __init__(self) -> None:
        self.tests: dict[str, TestInfo] = {}
        self.results: dict[str, TestResult] = {}
    
    def pytest_collection_modifyitems(
        self,
        session: pytest.Session,
        config: pytest.Cache,
        items: list[pytest.Item],
    ) -> None:
        del session 
        del config

        for item in items:
            self.tests[item.nodeid] = make_test_info(item);

    def pytest_runtest_logreport(self, report: pytest.TestReport) -> None:
        if report.when != "call":
            return
        
        test = self.tests.get(report.nodeid)

        if test is None:
            return

        status: str = get_status(report)

        longrepr = ""

        if report.longrepr is not None:
            longrepr = str(report.longrepr)

        self.results[report.nodeid] = TestResult(
            test = test,
            status = status,
            duration = float(report.duration),
            stdout = str(getattr(report, "capstdout", "") or ""),
            stderr = str(getattr(report, "capstderr", "") or ""),
            longrepr = longrepr,
        )

def make_test_info(item: pytest.Item) -> TestInfo:
    location = item.location
    class_name: str | None = None
    parent = item.parent
    line: int = 1

    if (parent is not None and parent.__class__.__name__ == "Class"):
        class_name = str(parent.name)

    if location[1] is not None:
        line = location[1] + 1

    keywords: list[str] = sorted(
        str(keyword)
        for keyword in item.keywords
    )

    markers: list[str] = sorted(
        marker.name
        for marker in item.iter_markers()
    )

    return TestInfo(
        node_id = str(item.nodeid),
        name = str(item.name),
        file = str(location[0]),
        function_name = str(item.name),
        class_name = class_name,
        line = line,
        keywords = keywords,
        markers = markers,
    )

def get_status(report: pytest.TestReport) -> str:
    if report.passed:
        return "passed"
    if report.failed:
        return "failed"
    if report.skipped:
        if getattr(report, "wasxfail", None) is not None:
            return "xfailed"
        return "skipped"
    return "unknown"

def run_pytest(arguments: list[str], plugin: Plugin) -> int:
    stdout = io.StringIO()
    stderr = io.StringIO()

    with (contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr)):
        exit_code = pytest.main(arguments, plugins=[plugin])

    if stdout.getvalue():
        _ = sys.stderr.write(stdout.getvalue())
    if stderr.getvalue():
        _ = sys.stderr.write(stderr.getvalue())

    return int(exit_code)

def collect(root: str, pytest_arguments: list[str]) -> int:
    plugin = Plugin()

    arguments = [
        root, "--rootdir", root, "--collect-only", "-p", "no:terminal",
        "--continue-on-collection-errors", "--import-mode=importlib",
    ]
    arguments.extend(pytest_arguments)

    _ = run_pytest(arguments, plugin)

    response = {
        "event": "collection",
        "tests": [
            asdict(test)
            for test in plugin.tests.values()
        ],
    }

    print(json.dumps(response, separators=(",", ":")))

    return 0

def build_run_arguments(root: str, test_nodes: list[str], pytest_arguments: list[str]) -> list[str]:
    arguments = [
        "--rootdir", root,
        "--continue-on-collection-errors", "--import-mode=importlib",
    ]

    arguments.extend(os.path.join(root, node_id) for node_id in test_nodes)
    arguments.extend(pytest_arguments)

    return arguments

def collect_run_response(
    plugin: Plugin, test_nodes: list[str], exit_code: int
) -> dict[str, object]:
    tests: list[dict[str, pytest.Item]] = []

    for node_id in test_nodes:
        result = plugin.results.get(node_id)
        if result is None:
            test = plugin.tests.get(node_id)

            if test is None:
                continue

            result = TestResult(
                test = test,
                status = "unknown",
                duration = 0.0,
                stdout = "",
                stderr = "",
                longrepr = "",
            )

        tests.append(asdict(result))

    return {
        "event": "run",
        "exit_code": exit_code,
        "interrupted": (exit_code == int(pytest.ExitCode.INTERRUPTED)),
        "tests": tests
    }

def run(root: str, test_nodes: list[str], pytest_arguments: list[str]) -> int:
    plugin = Plugin()

    arguments = ["-p", "no:terminal"] + build_run_arguments(root, test_nodes, pytest_arguments)
    exit_code = run_pytest(arguments, plugin)

    response = collect_run_response(plugin, test_nodes, exit_code)

    print(json.dumps(response, separators=(",", ":")))

    return exit_code

def run_interactive(root: str, test_nodes: list[str], result_file: str, pytest_arguments: list[str]) -> int:
    plugin = Plugin()

    arguments = ["-v"] + build_run_arguments(root, test_nodes, pytest_arguments)
    exit_code = int(pytest.main(arguments, plugins=[plugin]))

    response = collect_run_response(plugin, test_nodes, exit_code)

    with open(result_file, "w") as f:
        json.dump(response, f, separators=(",", ":"))

    return exit_code

def run_passthrough(root: str, test_nodes: list[str], pytest_arguments: list[str]) -> int:
    arguments = ["-v"] + build_run_arguments(root, test_nodes, pytest_arguments)
    return int(pytest.main(arguments))

def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="pytest_backend")
    subparsers = parser.add_subparsers(dest="command", required=True)

    collect_parser = subparsers.add_parser("collect")
    _ = collect_parser.add_argument("--root", default=".")
    _ = collect_parser.add_argument("pytest_arguments", nargs=argparse.REMAINDER)

    run_parser = subparsers.add_parser("run")
    _ = run_parser.add_argument("--root", default=".")
    _ = run_parser.add_argument("--test", action="append", default=[])
    _ = run_parser.add_argument("pytest_arguments", nargs=argparse.REMAINDER)

    run_interactive_parser = subparsers.add_parser("run-interactive")
    _ = run_interactive_parser.add_argument("--root", default=".")
    _ = run_interactive_parser.add_argument("--test", action="append", default=[])
    _ = run_interactive_parser.add_argument("--result-file", required=True)
    _ = run_interactive_parser.add_argument("pytest_arguments", nargs=argparse.REMAINDER)

    run_passthrough_parser = subparsers.add_parser("run-passthrough")
    _ = run_passthrough_parser.add_argument("--root", default=".")
    _ = run_passthrough_parser.add_argument("--test", action="append", default=[])
    _ = run_passthrough_parser.add_argument("pytest_arguments", nargs=argparse.REMAINDER)

    return parser

def main() -> int:
    parser = build_parser()
    args = parser.parse_args()

    if cast(str, args.command) == "collect":
        return collect(
            cast(str, args.root),
            cast(list[str], args.pytest_arguments),
        )

    if cast(str, args.command) == "run":
        return run(
            cast(str, args.root),
            cast(list[str], args.test),
            cast(list[str], args.pytest_arguments)
        )

    if cast(str, args.command) == "run-interactive":
        return run_interactive(
            cast(str, args.root),
            cast(list[str], args.test),
            cast(str, args.result_file),
            cast(list[str], args.pytest_arguments)
        )

    if cast(str, args.command) == "run-passthrough":
        return run_passthrough(
            cast(str, args.root),
            cast(list[str], args.test),
            cast(list[str], args.pytest_arguments)
        )

    return 1
