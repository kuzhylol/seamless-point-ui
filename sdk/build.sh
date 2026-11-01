#!/bin/sh
# Cross-compile seamless-point-ui with the Yocto SDK in docker.
# Usage: sdk/build.sh [cmake-args...]
#   SDK_INSTALLER=<path>  SDK installer (default: newest ../build/tmp/deploy/sdk/*-toolchain-*.sh)
#   REBUILD=1             rebuild the seamless-point-sdk image
# Output: build-sdk/seamless-point-ui
set -eu
IMAGE="seamless-point-sdk"
# Physical path: CMake's cache breaks when the same tree is reached through a symlink
UI_DIR="$(cd "$(dirname "$0")/.." && pwd -P)"
if [ "${REBUILD:-0}" = "1" ] || ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    SDK_INSTALLER="${SDK_INSTALLER:-$(ls -t "$UI_DIR"/../build/tmp/deploy/sdk/*-toolchain-*.sh 2>/dev/null | head -n 1)}"
    [ -f "$SDK_INSTALLER" ] || { echo "SDK installer not found, set SDK_INSTALLER" >&2; exit 1; }
    CTX="$(mktemp -d)"
    trap 'rm -rf "$CTX"' EXIT
    ln "$SDK_INSTALLER" "$CTX/sdk.sh" 2>/dev/null || cp "$SDK_INSTALLER" "$CTX/sdk.sh"
    docker build -t "$IMAGE" \
        --build-arg USER_ID="$(id -u)" --build-arg GROUP_ID="$(id -g)" \
        -f "$UI_DIR/sdk/Dockerfile" "$CTX"
fi
TTY=""
[ -t 0 ] && TTY="-it"
# shellcheck disable=SC2086
docker run --rm $TTY -v "$UI_DIR:$UI_DIR" -w "$UI_DIR" "$IMAGE" bash -c '
    set -e
    . /opt/sp-sdk/environment-setup-*
    cmake -S . -B build-sdk -DCMAKE_TOOLCHAIN_FILE="$CMAKE_TOOLCHAIN_FILE" \
        -DSP_UI_SYSTEM_LVGL=ON -DCMAKE_BUILD_TYPE=Release "$@"
    cmake --build build-sdk -j"$(nproc)"
' bash "$@"
