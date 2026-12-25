#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ -z "${MAINLINE_KERNEL:-}" ]; then
    for d in "$ROOT/../mainline-kernel" "$ROOT/.."; do
        if [ -d "$d/.work/kbuild" ]; then
            MAINLINE_KERNEL=$d
            break
        fi
    done
fi
: "${MAINLINE_KERNEL:?set MAINLINE_KERNEL to the mainline-kernel checkout}"
IMAGE=${KERNEL_IMAGE:-unihiker-mainline-kbuild:bookworm}

docker run --rm \
    -v "$MAINLINE_KERNEL":/work \
    -v "$ROOT":/m \
    "$IMAGE" \
    sh -c 'make -C /work/.work/kbuild M=/m ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- modules'
