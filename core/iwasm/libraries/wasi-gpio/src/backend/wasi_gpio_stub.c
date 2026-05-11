/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 *
 * Stub backend for platforms without a real GPIO driver. Pretends to succeed
 * so CI / desktop builds can link, but every read returns 0 and every write is
 * a no-op. Useful for unit testing the host wrapper without hardware.
 */

#include "../wasi_gpio_backend.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

bool
wasi_gpio_backend_parse_label(const char *label, int *out_pin_num)
{
    if (!label || !out_pin_num)
        return false;
    const char *p = label;
    if ((p[0] == 'G' || p[0] == 'g') && (p[1] == 'P' || p[1] == 'p')
        && (p[2] == 'I' || p[2] == 'i') && (p[3] == 'O' || p[3] == 'o'))
        p += 4;
    if (*p == '\0' || !isdigit((unsigned char)*p))
        return false;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p || v < 0)
        return false;
    *out_pin_num = (int)v;
    return true;
}

wasi_gpio_error_t
wasi_gpio_backend_digital_configure(wasi_gpio_pin_t *pin)
{
    (void)pin;
    return WASI_GPIO_OK;
}

void
wasi_gpio_backend_digital_release(wasi_gpio_pin_t *pin)
{
    (void)pin;
}

wasi_gpio_error_t
wasi_gpio_backend_digital_write(wasi_gpio_pin_t *pin,
                                wasi_gpio_pin_state_t state)
{
    (void)pin;
    (void)state;
    return WASI_GPIO_OK;
}

wasi_gpio_error_t
wasi_gpio_backend_digital_read(wasi_gpio_pin_t *pin,
                               wasi_gpio_pin_state_t *out_state)
{
    (void)pin;
    if (out_state)
        *out_state = WASI_GPIO_PIN_STATE_INACTIVE;
    return WASI_GPIO_OK;
}

wasi_gpio_error_t
wasi_gpio_backend_analog_configure(wasi_gpio_pin_t *pin)
{
    (void)pin;
    return WASI_GPIO_OK;
}

void
wasi_gpio_backend_analog_release(wasi_gpio_pin_t *pin)
{
    (void)pin;
}

wasi_gpio_error_t
wasi_gpio_backend_analog_write_raw(wasi_gpio_pin_t *pin, uint32_t value)
{
    (void)pin;
    (void)value;
    return WASI_GPIO_OK;
}

wasi_gpio_error_t
wasi_gpio_backend_analog_read_raw(wasi_gpio_pin_t *pin, uint32_t *out_value)
{
    (void)pin;
    if (out_value)
        *out_value = 0;
    return WASI_GPIO_OK;
}

void
wasi_gpio_backend_delay_ns(uint32_t ns)
{
#ifdef _WIN32
    Sleep((ns + 999999) / 1000000);
#else
    struct timespec t = { .tv_sec = ns / 1000000000u,
                          .tv_nsec = ns % 1000000000u };
    nanosleep(&t, NULL);
#endif
}

void
wasi_gpio_backend_delay_us(uint32_t us)
{
    wasi_gpio_backend_delay_ns(us * 1000u);
}

void
wasi_gpio_backend_delay_ms(uint32_t ms)
{
    wasi_gpio_backend_delay_ns(ms * 1000000u);
}
