#!/bin/bash -e
# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# 1. Build the wasm payload (requires WASI_SDK_PATH).
# 2. Configure ESP-IDF for esp32s3.
# 3. idf.py build / flash / monitor.

cd "$(dirname "$0")"

./wasm-app/build.sh
rm -rf build
idf.py set-target esp32s3
idf.py build
idf.py flash monitor
