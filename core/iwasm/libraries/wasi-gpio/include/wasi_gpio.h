/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/*
 * Guest-side declarations for `wasi:gpio@0.2.0` as exposed by WAMR.
 *
 * Spec reference: https://github.com/WebAssembly/wasi-gpio
 *
 * WAMR exposes the proposal as preview1-style core wasm imports under the
 * module names below. The function names match wit-bindgen's mangling
 * (`[method]X.Y`, `[resource-drop]X`, ...) so wasm compiled by wit-bindgen
 * could in principle link, but the ABI of `result<...>` returns is simplified
 * to `errno + out-pointer` rather than the canonical Component-Model layout.
 *
 * Differences from the WIT source:
 *   - Resources are bare `i32` handles. 0 is invalid.
 *   - The `get-digital-{in,out,in-out}` / `get-analog-{...}` constructors
 *     (commented out in the upstream WIT) are exposed here as plain functions
 *     on the same interface so that pins can actually be acquired.
 *   - `pollable`-returning watch-* methods always yield error 8
 *     (operation-not-supported) until WAMR has a `wasi:io/poll` runtime.
 */

#ifndef WASI_GPIO_GUEST_H
#define WASI_GPIO_GUEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t wasi_gpio_handle_t;
typedef uint32_t wasi_gpio_pollable_t;

typedef enum {
    WASI_GPIO_OK = 0,
    WASI_GPIO_HARDWARE_FAULT = 1,
    WASI_GPIO_ALREADY_IN_USE = 2,
    WASI_GPIO_PIN_NOT_ALLOWED = 3,
    WASI_GPIO_PIN_MODE_NOT_ALLOWED = 4,
    WASI_GPIO_UNDEFINED_PIN_LABEL = 5,
    WASI_GPIO_PIN_MODE_NOT_AVAILABLE = 6,
    WASI_GPIO_WOULD_BLOCK = 7,
    WASI_GPIO_OPERATION_NOT_SUPPORTED = 8,
    WASI_GPIO_OTHER = 9,
} wasi_gpio_error_t;

typedef enum {
    WASI_GPIO_PIN_STATE_ACTIVE = 0,
    WASI_GPIO_PIN_STATE_INACTIVE = 1,
} wasi_gpio_pin_state_t;

typedef enum {
    WASI_GPIO_ACTIVE_HIGH = 0,
    WASI_GPIO_ACTIVE_LOW = 1,
} wasi_gpio_active_level_t;

typedef enum {
    WASI_GPIO_PIN_MODE_IN = 0,
    WASI_GPIO_PIN_MODE_OUT = 1,
    WASI_GPIO_PIN_MODE_IN_OUT = 2,
} wasi_gpio_pin_mode_t;

typedef enum {
    WASI_GPIO_PULL_NONE = 0,
    WASI_GPIO_PULL_UP = 1,
    WASI_GPIO_PULL_DOWN = 2,
} wasi_gpio_pull_t;

/* digital-flags (matches WIT flag bit ordering) */
#define WASI_GPIO_FLAG_ACTIVE_HIGH (1u << 0)
#define WASI_GPIO_FLAG_ACTIVE_LOW (1u << 1)
#define WASI_GPIO_FLAG_PULL_UP (1u << 2)
#define WASI_GPIO_FLAG_PULL_DOWN (1u << 3)

/* The import_module / import_name attributes only make sense when compiling
 * for wasm. The host wrapper sources include this header for the shared type
 * and constant definitions, in which case we want them to be no-ops. */
#if defined(__wasm__) || defined(__wasm32__) || defined(__wasm64__)
#define WASI_GPIO_IMPORT(module, name) \
    __attribute__((import_module(module), import_name(name)))
#else
#define WASI_GPIO_IMPORT(module, name)
#endif

#define WASI_GPIO_IMPORT_DIGITAL(name) \
    WASI_GPIO_IMPORT("wasi:gpio/digital@0.2.0", name)
#define WASI_GPIO_IMPORT_ANALOG(name) \
    WASI_GPIO_IMPORT("wasi:gpio/analog@0.2.0", name)
#define WASI_GPIO_IMPORT_DELAY(name) \
    WASI_GPIO_IMPORT("wasi:gpio/delay@0.2.0", name)

/* ---------------------------------------------------------------- delay */

void
wasi_gpio_delay_ns(uint32_t ns) WASI_GPIO_IMPORT_DELAY("delay-ns");
void
wasi_gpio_delay_us(uint32_t us) WASI_GPIO_IMPORT_DELAY("delay-us");
void
wasi_gpio_delay_ms(uint32_t ms) WASI_GPIO_IMPORT_DELAY("delay-ms");

/* -------------------------------------------------------------- digital */

/* Constructors (WAMR extension; spec keeps these commented out) */
wasi_gpio_error_t
wasi_gpio_get_digital_in(const char *label, uint32_t flags,
                         wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_DIGITAL("get-digital-in");
wasi_gpio_error_t
wasi_gpio_get_digital_out(const char *label, uint32_t flags,
                          wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_DIGITAL("get-digital-out");
wasi_gpio_error_t
wasi_gpio_get_digital_in_out(const char *label, uint32_t flags,
                             wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_DIGITAL("get-digital-in-out");

void
wasi_gpio_drop_digital_in(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[resource-drop]digital-in-pin");
void
wasi_gpio_drop_digital_out(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[resource-drop]digital-out-pin");
void
wasi_gpio_drop_digital_in_out(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[resource-drop]digital-in-out-pin");

/* digital-out-pin */
wasi_gpio_error_t
wasi_gpio_digital_out_set_state(wasi_gpio_handle_t h,
                                wasi_gpio_pin_state_t state)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-out-pin.set-state");
wasi_gpio_error_t
wasi_gpio_digital_out_set_active(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-out-pin.set-active");
wasi_gpio_error_t
wasi_gpio_digital_out_set_inactive(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-out-pin.set-inactive");
wasi_gpio_error_t
wasi_gpio_digital_out_toggle(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-out-pin.toggle");

/* digital-in-pin */
wasi_gpio_error_t
wasi_gpio_digital_in_read(wasi_gpio_handle_t h,
                          wasi_gpio_pin_state_t *out_state)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-in-pin.read");
wasi_gpio_error_t
wasi_gpio_digital_in_is_active(wasi_gpio_handle_t h, uint8_t *out_bool)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-in-pin.is-active");
wasi_gpio_error_t
wasi_gpio_digital_in_is_inactive(wasi_gpio_handle_t h, uint8_t *out_bool)
    WASI_GPIO_IMPORT_DIGITAL("[method]digital-in-pin.is-inactive");

/* --------------------------------------------------------------- analog */

wasi_gpio_error_t
wasi_gpio_get_analog_in(const char *label, uint32_t flags,
                        wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_ANALOG("get-analog-in");
wasi_gpio_error_t
wasi_gpio_get_analog_out(const char *label, uint32_t flags,
                         wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_ANALOG("get-analog-out");
wasi_gpio_error_t
wasi_gpio_get_analog_in_out(const char *label, uint32_t flags,
                            wasi_gpio_handle_t *out_handle)
    WASI_GPIO_IMPORT_ANALOG("get-analog-in-out");

void
wasi_gpio_drop_analog_in(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_ANALOG("[resource-drop]analog-in-pin");
void
wasi_gpio_drop_analog_out(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_ANALOG("[resource-drop]analog-out-pin");
void
wasi_gpio_drop_analog_in_out(wasi_gpio_handle_t h)
    WASI_GPIO_IMPORT_ANALOG("[resource-drop]analog-in-out-pin");

wasi_gpio_error_t
wasi_gpio_analog_out_set_value_raw(wasi_gpio_handle_t h, uint32_t value)
    WASI_GPIO_IMPORT_ANALOG("[method]analog-out-pin.set-value-raw");
wasi_gpio_error_t
wasi_gpio_analog_out_set_value(wasi_gpio_handle_t h, float value)
    WASI_GPIO_IMPORT_ANALOG("[method]analog-out-pin.set-value");

wasi_gpio_error_t
wasi_gpio_analog_in_read_raw(wasi_gpio_handle_t h, uint32_t *out_value)
    WASI_GPIO_IMPORT_ANALOG("[method]analog-in-pin.read-raw");
wasi_gpio_error_t
wasi_gpio_analog_in_read(wasi_gpio_handle_t h, float *out_value)
    WASI_GPIO_IMPORT_ANALOG("[method]analog-in-pin.read");

#ifdef __cplusplus
}
#endif

#endif /* WASI_GPIO_GUEST_H */
