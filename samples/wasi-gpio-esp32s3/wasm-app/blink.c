/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 * Toggle GPIO 21 once per second using wasi-gpio + wasi-gpio/delay. Adjust
 * BLINK_PIN to whichever GPIO drives an LED on your board (the on-board LED
 * on most ESP32-S3 dev kits is on GPIO 48 or 38).
 */

#include <stdint.h>
#include "wasi_gpio.h"

#define BLINK_PIN "21"

int
main(void)
{
    wasi_gpio_handle_t led;
    wasi_gpio_error_t err =
        wasi_gpio_get_digital_out(BLINK_PIN, WASI_GPIO_FLAG_ACTIVE_HIGH, &led);
    if (err != WASI_GPIO_OK)
        return (int)err;

    for (;;) {
        wasi_gpio_digital_out_set_active(led);
        wasi_gpio_delay_ms(500);
        wasi_gpio_digital_out_set_inactive(led);
        wasi_gpio_delay_ms(500);
    }
    /* unreachable */
}
