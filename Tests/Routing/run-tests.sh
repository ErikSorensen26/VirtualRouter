#!/bin/sh
# Builds the test image and runs the routing pytests in a throwaway container.
#
# Usage: ./run-tests.sh [--parallel[=N]] [pytest arguments]      (default: src/routing -v)
#   ./run-tests.sh src/routing/ospf_nbma -v
#   ./run-tests.sh --parallel=10 src/routing/ospf       10 containers at once, each running the whole selection;
#                                                       a test passes only if all 10 pass it (default N is 10)
#   ./run-tests.sh --backend <pytest_backend arguments>    how pytest_backend, and so TestSelection, gets here
#
# Build the router first: cmake --build build -j8
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO=$(CDPATH= cd -- "$HERE/../.." && pwd)
GCC_DIR=${GCC_DIR:-/opt/gcc-16}
IMAGE=vrtest-routing

# --instance NAME DIR is how run_parallel.py starts each of its containers; DIR gets that instance's results.
PARALLEL=
INSTANCE=
RESULTS=
while [ $# -gt 0 ]; do
    case "$1" in
        --parallel) PARALLEL=10; shift ;;
        --parallel=*) PARALLEL=${1#--parallel=}; shift ;;
        --instance) INSTANCE=${2:?}; RESULTS=${3:?}; shift 3 ;;
        *) break ;;
    esac
done

case "$PARALLEL" in
    *[!0-9]*|0) echo "run-tests: --parallel needs a number of instances, 1 or more" >&2; exit 2 ;;
esac

if [ ! -x "$REPO/build/VirtualRouterExec" ]; then
    echo "run-tests: $REPO/build/VirtualRouterExec is missing; build the router first" >&2
    exit 1
fi
if [ ! -d "$GCC_DIR/lib64" ]; then
    echo "run-tests: $GCC_DIR/lib64 is missing; set GCC_DIR to the GCC the router was built with" >&2
    exit 1
fi

BACKEND=
if [ "${1:-}" = "--backend" ]; then BACKEND=${2:-}; fi

if [ -n "$PARALLEL" ] && [ -n "$BACKEND" ]; then
    echo "run-tests: --parallel is not available through TestSelection" >&2
    exit 2
fi

# Cached after the first build, which needs network access for apt and pip. The backend's output is read by
# TestSelection, so there the build only speaks when it fails. Parallel instances share the one build.
if [ -n "${VR_SKIP_BUILD:-}" ]; then
    :
elif [ -z "$BACKEND" ]; then
    docker build -t "$IMAGE" "$HERE"
elif ! LOG=$(docker build -t "$IMAGE" "$HERE" 2>&1); then
    printf '%s\n' "$LOG" >&2
    exit 1
fi

if [ -n "$PARALLEL" ]; then
    exec python3 "$HERE/run_parallel.py" "$PARALLEL" "$@"
fi

# A terminal gets one in the container too (colour, live output, Ctrl-C). `run` answers through its output, so it
# never takes a terminal, and leaves the caller's keyboard alone. A parallel instance has no terminal either.
TTY=-i
if [ -t 0 ] && [ -t 1 ]; then TTY=-it; fi
if [ "$BACKEND" = "run" ] || [ -n "$INSTANCE" ]; then TTY=; fi

# `run-interactive` writes its result to a file the caller reads, so that one file is shared and writable. It is
# mounted outside /tmp: fs.protected_regular stops even root rewriting another user's file in a sticky directory.
RESULT_FILE=
PREVIOUS=
REMAINING=$#
while [ "$REMAINING" -gt 0 ]; do
    ARGUMENT=$1
    shift
    if [ "$PREVIOUS" = "--result-file" ]; then
        RESULT_FILE=$ARGUMENT
        set -- "$@" /result-file
    else
        set -- "$@" "$ARGUMENT"
    fi
    PREVIOUS=$ARGUMENT
    REMAINING=$((REMAINING - 1))
done

# The project sits at the same paths as on the host, so test names and files match on both sides. The
# capabilities let the tests create network namespaces and veth links, which stay inside the container.
# --init forwards signals and reaps the routers; --rm removes the container, leaving its output in the terminal.
# A parallel instance is named so it can be stopped, and writes its JUnit results into its own directory.
exec docker run --rm --init $TTY \
    --network none \
    --cap-add NET_ADMIN --cap-add SYS_ADMIN --cap-add NET_RAW \
    --security-opt apparmor=unconfined \
    -e TERM="${TERM:-xterm}" \
    -e VR_REPO="$REPO" \
    -e PYTHONPATH="$REPO/Tests/Routing" \
    -v "$REPO/build":/host-build:ro \
    -v "$REPO/VirtualRouter":"$REPO/VirtualRouter":ro \
    -v "$HERE":"$HERE":ro \
    -v "$GCC_DIR":/opt/gcc-16:ro \
    ${RESULT_FILE:+-v "$RESULT_FILE:/result-file"} \
    ${INSTANCE:+--name "$INSTANCE"} \
    ${RESULTS:+-v "$RESULTS:/results" -e VR_JUNIT=/results/junit.xml -e VR_HEARTBEAT=/results/heartbeat} \
    "$IMAGE" "$@"
