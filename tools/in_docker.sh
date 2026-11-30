#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Run a command from the repo root in a Linux container: the host tests build the firmware's C for this computer,
# and that C (gfx.c's sections, for one) is written for Linux's compiler, not macOS's. tests/run_tests.sh and
# tests/run_host.sh call this by themselves off Linux; the firmware build has its own container (tools/build.py).
#   tools/in_docker.sh sh tests/run_tests.sh
#   DINGHY_DOCKER=0 sh tests/run_tests.sh      never use the container (your own Linux toolchain)
#   AC79_SDK                                   the JieLi AC79 SDK (default: ~/fw-AC79_AIoT_SDK), read-only in it
# The image (Debian, cc, Python 3, Pillow) is made once, as dinghy-host:1; bump the tag when the list changes.
set -e
cd "$(dirname "$0")/.."
IMAGE=dinghy-host:1
command -v docker >/dev/null 2>&1 && docker info >/dev/null 2>&1 || {
    echo "in_docker.sh: Docker is not running (or DINGHY_DOCKER=0 to run here)"; exit 1; }
if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "in_docker.sh: making $IMAGE (once)"
    docker build -q -t "$IMAGE" - >/dev/null <<'EOF'
FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev python3 python3-pil \
    && rm -rf /var/lib/apt/lists/*
EOF
fi
SDK="${AC79_SDK:-$HOME/fw-AC79_AIoT_SDK}"
set -- -e DINGHY_IN_DOCKER=1 -e HOME=/tmp -e BOARD -e MODEL -e APP_VER "$IMAGE" "$@"
[ -d "$SDK" ] && set -- -v "$SDK:/sdk:ro" -e AC79_SDK=/sdk "$@"
[ -t 0 ] && [ -t 1 ] && set -- -it "$@"
exec docker run --rm --user "$(id -u):$(id -g)" -v "$PWD:/work" -w /work "$@"
