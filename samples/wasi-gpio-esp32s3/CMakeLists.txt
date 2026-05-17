# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# ESP-IDF top-level project file for the wasi-gpio blink demo.
# Build with:  idf.py set-target esp32s3 && idf.py build flash monitor

cmake_minimum_required(VERSION 3.14)

# Register the in-tree WAMR component without going through the IDF Component
# Manager. EXTRA_COMPONENT_DIRS points to the directory that *contains* the
# `wamr/` component dir; ESP-IDF then picks it up as a regular component named
# `wamr`. This avoids the name-mismatch problems that arise with newer IDF
# versions when `override_path` points to a repo whose directory name differs
# from the manifest dependency name (`wasm-micro-runtime`).
set(EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../../build-scripts/esp-idf)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(wamr-wasi-gpio-esp32s3)
