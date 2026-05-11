/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#ifndef WASI_GPIO_HOST_H
#define WASI_GPIO_HOST_H

#include "lib_export.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The interface module names follow the wit-bindgen core-wasm convention for
 * `wasi:gpio@0.2.0`. The function names also follow the wit-bindgen mangling
 * (`[method]X.Y`, `[resource-drop]X`, etc.), but the ABI is intentionally
 * simplified vs. the canonical Component-Model ABI: every fallible function
 * returns an `i32` `gpio-error` code and writes its successful payload through
 * a caller-supplied out-pointer. See include/wasi_gpio.h for the guest C view. */

#define WASI_GPIO_MODULE_DIGITAL "wasi:gpio/digital@0.2.0"
#define WASI_GPIO_MODULE_ANALOG "wasi:gpio/analog@0.2.0"
#define WASI_GPIO_MODULE_DELAY "wasi:gpio/delay@0.2.0"

uint32_t
get_wasi_gpio_digital_export_apis(NativeSymbol **p_native_symbols);

uint32_t
get_wasi_gpio_analog_export_apis(NativeSymbol **p_native_symbols);

uint32_t
get_wasi_gpio_delay_export_apis(NativeSymbol **p_native_symbols);

bool
wasi_gpio_initialize(void);

void
wasi_gpio_destroy(void);

#ifdef __cplusplus
}
#endif

#endif /* WASI_GPIO_HOST_H */
