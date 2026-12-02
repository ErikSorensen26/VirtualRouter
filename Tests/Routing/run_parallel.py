#!/usr/bin/env python3
"""Runs the routing tests in several containers at once; a test passes only if every instance passed it.

Started by `run-tests.sh --parallel[=N]`, which has already built the image. Usage: run_parallel.py N [pytest args]
"""
from __future__ import annotations

import os
import re
import signal
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field

HERE = os.path.dirname(os.path.abspath(__file__))
RUN_TESTS = os.path.join(HERE, "run-tests.sh")
FINISHED = re.compile(r" (PASSED|FAILED|SKIPPED|XFAIL|XPASS|ERROR)\b")


@dataclass
class Instance:
    number: int
    name: str
    directory: str
    process: subprocess.Popen[bytes] | None = None
    results: dict[str, tuple[str, str]] = field(default_factory=dict)  # test -> (status, failure message)
    problem: str = ""  # set when the instance produced no usable results

    @property
    def log(self) -> str:
        return os.path.join(self.directory, "output.log")

    @property
    def heartbeat(self) -> str:
        return os.path.join(self.directory, "heartbeat")

    def finished_tests(self) -> int:
        try:
            with open(self.log, errors="replace") as handle:
                return sum(1 for line in handle if FINISHED.search(line))
        except OSError:
            return 0


def start(count: int, arguments: list[str], out: str) -> list[Instance]:
    # -v makes pytest print one line per finished test, which is what the progress line counts.
    if not any(argument.startswith("-v") for argument in arguments):
        arguments = arguments + ["-v"]

    environment = dict(os.environ, VR_SKIP_BUILD="1")
    instances = []
    for number in range(1, count + 1):
        directory = os.path.join(out, "instance-%02d" % number)
        os.makedirs(directory)
        instance = Instance(number, "vrtest-par-%d-%d" % (os.getpid(), number), directory)
        open(instance.heartbeat, "w").close()
        instance.process = subprocess.Popen(
            [RUN_TESTS, "--instance", instance.name, instance.directory] + arguments,
            stdin=subprocess.DEVNULL,
            stdout=open(instance.log, "wb"),
            stderr=subprocess.STDOUT,
            env=environment,
            start_new_session=True,  # Ctrl-C reaches this script only, which stops the containers itself
        )
        instances.append(instance)
    return instances


def beat(instances: list[Instance]) -> None:
    # A container stops itself when this goes quiet, so it still ends if this process is killed outright.
    for instance in instances:
        try:
            os.utime(instance.heartbeat, None)
        except OSError:
            pass


def stop_all(instances: list[Instance]) -> None:
    names = [i.name for i in instances if i.process is not None and i.process.poll() is None]
    if names:
        subprocess.run(["docker", "kill", *names], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
    for instance in instances:
        if instance.process is not None:
            try:
                instance.process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                instance.process.kill()


def wait(instances: list[Instance]) -> None:
    tty = sys.stdout.isatty()
    began = time.time()
    last_report = 0.0
    while any(i.process is not None and i.process.poll() is None for i in instances):
        beat(instances)
        time.sleep(1)
        done = sum(1 for i in instances if i.process.poll() is not None)
        counts = [i.finished_tests() for i in instances]
        elapsed = int(time.time() - began)
        line = "%d/%d instances finished | tests finished per instance: %d to %d | %d:%02d elapsed" % (
            done, len(instances), min(counts), max(counts), elapsed // 60, elapsed % 60,
        )
        if tty:
            print("\r" + line + "\033[K", end="", flush=True)
        elif time.time() - last_report >= 15:
            print(line, flush=True)
            last_report = time.time()
    if tty:
        print()


def read_results(instance: Instance) -> None:
    path = os.path.join(instance.directory, "junit.xml")
    code = instance.process.returncode if instance.process is not None else None
    try:
        root = ET.parse(path).getroot()
    except (OSError, ET.ParseError):
        instance.problem = "no results file (exit code %s); see %s" % (code, instance.log)
        return

    for case in root.iter("testcase"):
        name = "%s::%s" % (case.get("classname", "").replace(".", "/").removeprefix("src/") + ".py", case.get("name"))
        status, message = "passed", ""
        for child in case:
            if child.tag in ("failure", "error"):
                status = "failed"
                text = child.get("message") or (child.text or "")
                message = (text.strip().splitlines() or [""])[0][:200]
                break
            if child.tag == "skipped":
                status = "skipped"
        instance.results[name] = (status, message)


def report(instances: list[Instance], interrupted: bool) -> bool:
    for instance in instances:
        read_results(instance)

    tests = sorted({name for i in instances for name in i.results})
    total = len(instances)
    failed, skipped, passed = [], [], 0

    for name in tests:
        outcomes = [i.results.get(name, ("missing", "")) for i in instances]
        bad = [(i.number, o) for i, o in zip(instances, outcomes) if o[0] in ("failed", "missing")]
        if bad:
            failed.append((name, outcomes, bad))
        elif all(o[0] == "skipped" for o in outcomes):
            skipped.append(name)
        else:
            passed += 1

    print("=" * 78)
    print("%d tests, %d instances; a test passes only if all %d pass it" % (len(tests), total, total))
    print("=" * 78)

    for name, outcomes, bad in failed:
        ok = sum(1 for o in outcomes if o[0] in ("passed", "skipped"))
        print("FAIL  %s  (passed in %d of %d)" % (name, ok, total))
        seen = set()
        for number, (status, message) in bad:
            summary = message if status == "failed" else "no result reported"
            if summary not in seen:
                seen.add(summary)
                same = [str(n) for n, (s, m) in bad if (m if s == "failed" else "no result reported") == summary]
                print("      instance %s: %s" % (",".join(same), summary or "failed"))

    for instance in instances:
        if instance.problem:
            print("instance %d: %s" % (instance.number, instance.problem))

    print("-" * 78)
    print("%d passed in every instance, %d failed in at least one, %d skipped%s" % (
        passed, len(failed), len(skipped), "  (INTERRUPTED: results are partial)" if interrupted else ""))
    return not failed and not any(i.problem for i in instances) and not interrupted


def main() -> int:
    if len(sys.argv) < 2 or not sys.argv[1].isdigit() or int(sys.argv[1]) < 1:
        print("usage: run_parallel.py INSTANCES [pytest arguments]", file=sys.stderr)
        return 2

    count = int(sys.argv[1])
    out = tempfile.mkdtemp(prefix="vrtest-parallel-%s-" % time.strftime("%Y%m%d-%H%M%S"))
    cores = os.cpu_count() or 1
    print("running %d instances at once (%d cores, load average %.1f); logs in %s" % (
        count, cores, os.getloadavg()[0], out), flush=True)

    instances = start(count, sys.argv[2:], out)
    interrupted = False
    try:
        wait(instances)
    except KeyboardInterrupt:
        interrupted = True
        print("\ninterrupted: stopping the containers", flush=True)
        signal.signal(signal.SIGINT, signal.SIG_IGN)  # a second Ctrl-C must not cut the cleanup short
        stop_all(instances)

    everything_passed = report(instances, interrupted)
    print("logs and per-instance results: %s" % out)
    if interrupted:
        return 130
    return 0 if everything_passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
