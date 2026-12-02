#!/bin/sh
# Runs inside the container: makes a writable copy of the router's runtime files, then hands over to pytest.
set -e

# The router writes into its working directory, and the host's build/ is mounted read-only.
mkdir -p "$VR_REPO/build"
cp /host-build/VirtualRouterExec "$VR_REPO/build/"
cp -r /host-build/configs /host-build/commands /host-build/dir "$VR_REPO/build/"

# Removed so the router compiles the mounted grammar and show formats instead of trusting an old binary.
rm -f "$VR_REPO/build/configs/Commands.bin"

cd "$VR_REPO/Tests/Routing"

# The project is read-only, so pytest keeps no cache. A parallel instance also records its results as JUnit XML.
export PYTEST_ADDOPTS="-p no:cacheprovider${VR_JUNIT:+ --junitxml=$VR_JUNIT}"

# A parallel instance dies with its runner: the runner touches this file every second, and a stale one means the
# runner is gone, even if it was killed outright. Pytest gets Ctrl-C to stop its routers, then is killed if it lingers.
if [ -n "${VR_HEARTBEAT:-}" ]; then
    MAIN=$$
    (
        while kill -0 "$MAIN" 2>/dev/null; do
            sleep 3
            BEAT=$(stat -c %Y "$VR_HEARTBEAT" 2>/dev/null || echo 0)
            if [ $(( $(date +%s) - BEAT )) -gt "${VR_HEARTBEAT_GRACE:-20}" ]; then
                echo "run-tests: the runner stopped answering; stopping this instance" >&2
                kill -INT "$MAIN" 2>/dev/null
                sleep 15
                kill -KILL "$MAIN" 2>/dev/null
                exit 0
            fi
        done
    ) &
fi

# exec, so Ctrl-C reaches pytest: it stops the routers, prints its summary and ends the container.
if [ "${1:-}" = "--backend" ]; then
    shift
    exec python3 -m pytest_backend "$@"
fi

[ $# -eq 0 ] && set -- src/routing -v
exec python3 -m pytest -rfE "$@"
