/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#ifndef WASI_GPIO_BACKEND_H
#define WASI_GPIO_BACKEND_H

#include <stdint.h>
#include <stdbool.h>

#include "wasi_gpio.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Internal pin descriptor stored per resource handle. The platform backend
 * receives this verbatim and does whatever native bookkeeping it needs. */
typedef struct wasi_gpio_pin {
    int pin_num;             /* numeric platform pin id (e.g. ESP-IDF gpio_num_t) */
    wasi_gpio_pin_mode_t mode;
    wasi_gpio_active_level_t active_level;
    wasi_gpio_pull_t pull;
    bool is_analog;          /* true for analog/PWM/ADC pins */
    void *backend_ctx;       /* opaque per-pin backend state */
} wasi_gpio_pin_t;

/* Parse a pin label (e.g. "0", "21", "GPIO5") into a numeric pin id.
 * Returns true on success. The current ESP-IDF backend accepts a bare decimal
 * number and an optional "GPIO" prefix (case-insensitive). */
bool
wasi_gpio_backend_parse_label(const char *label, int *out_pin_num);

/* Configure a freshly-acquired digital pin. */
wasi_gpio_error_t
wasi_gpio_backend_digital_configure(wasi_gpio_pin_t *pin);

/* Tear down the platform state of a digital pin. */
void
wasi_gpio_backend_digital_release(wasi_gpio_pin_t *pin);

wasi_gpio_error_t
wasi_gpio_backend_digital_write(wasi_gpio_pin_t *pin,
                                wasi_gpio_pin_state_t state);
wasi_gpio_error_t
wasi_gpio_backend_digital_read(wasi_gpio_pin_t *pin,
                               wasi_gpio_pin_state_t *out_state);

/* Configure a freshly-acquired analog pin. mode determines whether this is an
 * input (ADC), output (PWM/DAC), or in/out. */
wasi_gpio_error_t
wasi_gpio_backend_analog_configure(wasi_gpio_pin_t *pin);
void
wasi_gpio_backend_analog_release(wasi_gpio_pin_t *pin);

/* `value` is a 32-bit unsigned scaled to the platform's native PWM/DAC
 * resolution (cf. spec semantics: u32 max == "fully active state"). */
wasi_gpio_error_t
wasi_gpio_backend_analog_write_raw(wasi_gpio_pin_t *pin, uint32_t value);

/* Reads the platform ADC and stores a 0..UINT32_MAX scaled value. */
wasi_gpio_error_t
wasi_gpio_backend_analog_read_raw(wasi_gpio_pin_t *pin, uint32_t *out_value);

/* Delay primitives. */
void
wasi_gpio_backend_delay_ns(uint32_t ns);
void
wasi_gpio_backend_delay_us(uint32_t us);
void
wasi_gpio_backend_delay_ms(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* WASI_GPIO_BACKEND_H */
