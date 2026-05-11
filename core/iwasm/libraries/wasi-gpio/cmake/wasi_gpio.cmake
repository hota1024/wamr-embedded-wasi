# Copyright (C) 2024 The WAMR Embedded WASI Authors.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

set (WASI_GPIO_DIR ${CMAKE_CURRENT_LIST_DIR}/..)

include_directories(${WASI_GPIO_DIR}/include)

set (WASI_GPIO_SOURCES
    ${WASI_GPIO_DIR}/src/wasi_gpio.c
)

if (WAMR_BUILD_PLATFORM STREQUAL "esp-idf")
    list (APPEND WASI_GPIO_SOURCES
        ${WASI_GPIO_DIR}/src/backend/wasi_gpio_esp_idf.c)
    add_definitions (-DWASI_GPIO_BACKEND_ESP_IDF=1)
else ()
    list (APPEND WASI_GPIO_SOURCES
        ${WASI_GPIO_DIR}/src/backend/wasi_gpio_stub.c)
    add_definitions (-DWASI_GPIO_BACKEND_STUB=1)
endif ()
