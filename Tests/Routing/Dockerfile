# Image for the routing pytests. Run them with ./run-tests.sh, which builds this and mounts the repo into it.
#
# The router is not built here: the host's build/VirtualRouterExec is mounted in, so the base image has to match
# the host distribution, and the host's GCC 16 is mounted for its runtime libraries.
FROM ubuntu:24.04

# System tools the harness calls (ip, ping, tcpdump, nsenter) and the router's shared libraries.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates \
        python3 \
        python3-venv \
        iproute2 \
        iputils-ping \
        tcpdump \
        libtelnet2 \
        zlib1g \
    && rm -rf /var/lib/apt/lists/*

# The pip libraries the tests need.
RUN python3 -m venv /opt/venv \
    && /opt/venv/bin/pip install --no-cache-dir \
        pytest==7.4.4 \
        pexpect==4.9.0

# VR_IN_CONTAINER tells pytest_backend to run the tests here instead of starting another container.
ENV PATH=/opt/venv/bin:$PATH \
    LD_LIBRARY_PATH=/opt/gcc-16/lib64 \
    VR_IN_CONTAINER=1 \
    PYTHONDONTWRITEBYTECODE=1 \
    PYTHONUNBUFFERED=1

COPY --chmod=755 docker-entrypoint.sh /usr/local/bin/docker-entrypoint.sh

ENTRYPOINT ["/usr/local/bin/docker-entrypoint.sh"]
