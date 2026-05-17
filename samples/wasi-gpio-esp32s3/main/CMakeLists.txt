# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# Build the precompiled wasm with `wasm-app/build.sh` (requires wasi-sdk)
# before running `idf.py build`. The resulting blink.wasm is embedded into
# the firmware via EMBED_FILES.

set (WASM_BIN ${CMAKE_CURRENT_LIST_DIR}/../wasm-app/blink.wasm)

idf_component_register(
    SRCS "main.c"
    INCLUDE_DIRS "."
    EMBED_FILES "${WASM_BIN}"
    REQUIRES wasm-micro-runtime pthread driver esp_timer)
