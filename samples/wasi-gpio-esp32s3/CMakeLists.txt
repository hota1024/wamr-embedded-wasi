# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
#
# ESP-IDF top-level project file for the wasi-gpio blink demo.
# Build with:  idf.py set-target esp32s3 && idf.py build flash monitor

cmake_minimum_required(VERSION 3.14)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(wamr-wasi-gpio-esp32s3)
