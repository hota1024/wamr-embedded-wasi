#!/bin/bash -e
# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Build wasm-app/blink.c into blink.wasm using wasi-sdk.
# Requires WASI_SDK_PATH to point at a wasi-sdk install (https://github.com/WebAssembly/wasi-sdk).

set -e

cd "$(dirname "$0")"

if [[ -z "${WASI_SDK_PATH}" ]]; then
    echo "ERROR: please set WASI_SDK_PATH to your wasi-sdk install dir" >&2
    exit 1
fi

CC="${WASI_SDK_PATH}/bin/clang"
SYSROOT="${WASI_SDK_PATH}/share/wasi-sysroot"
HOST_INCLUDE="../../../core/iwasm/libraries/wasi-gpio/include"

"${CC}" \
    --target=wasm32-wasi \
    --sysroot="${SYSROOT}" \
    -I"${HOST_INCLUDE}" \
    -nostartfiles -fno-builtin \
    -O2 \
    -Wl,--no-entry \
    -Wl,--export=main \
    -Wl,--allow-undefined \
    -o blink.wasm \
    blink.c

echo "wrote $(pwd)/blink.wasm ($(stat -c%s blink.wasm 2>/dev/null || stat -f%z blink.wasm) bytes)"
