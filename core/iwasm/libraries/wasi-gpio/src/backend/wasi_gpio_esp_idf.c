/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include "../wasi_gpio_backend.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_idf_version.h"
#include "esp_rom_sys.h"
#include "driver/gpio.h"
#include "driver/ledc.h"

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
#include "esp_adc/adc_oneshot.h"
#define WASI_GPIO_HAS_ADC_ONESHOT 1
#else
#define WASI_GPIO_HAS_ADC_ONESHOT 0
#endif

/* ----------------------------------------------------------------- label */

bool
wasi_gpio_backend_parse_label(const char *label, int *out_pin_num)
{
    if (!label || !out_pin_num)
        return false;
    const char *p = label;
    /* Accept an optional "GPIO" prefix (case-insensitive) */
    if ((p[0] == 'G' || p[0] == 'g') && (p[1] == 'P' || p[1] == 'p')
        && (p[2] == 'I' || p[2] == 'i') && (p[3] == 'O' || p[3] == 'o'))
        p += 4;
    if (*p == '\0' || !isdigit((unsigned char)*p))
        return false;
    char *end = NULL;
    long v = strtol(p, &end, 10);
    if (end == p || v < 0 || v > GPIO_NUM_MAX)
        return false;
    *out_pin_num = (int)v;
    return true;
}

/* --------------------------------------------------------------- digital */

wasi_gpio_error_t
wasi_gpio_backend_digital_configure(wasi_gpio_pin_t *pin)
{
    gpio_config_t io = { 0 };
    io.pin_bit_mask = 1ULL << pin->pin_num;

    switch (pin->mode) {
        case WASI_GPIO_PIN_MODE_OUT:
            io.mode = GPIO_MODE_OUTPUT;
            break;
        case WASI_GPIO_PIN_MODE_IN:
            io.mode = GPIO_MODE_INPUT;
            break;
        case WASI_GPIO_PIN_MODE_IN_OUT:
            io.mode = GPIO_MODE_INPUT_OUTPUT;
            break;
        default:
            return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    }

    io.pull_up_en = (pin->pull == WASI_GPIO_PULL_UP) ? GPIO_PULLUP_ENABLE
                                                     : GPIO_PULLUP_DISABLE;
    io.pull_down_en = (pin->pull == WASI_GPIO_PULL_DOWN)
                          ? GPIO_PULLDOWN_ENABLE
                          : GPIO_PULLDOWN_DISABLE;
    io.intr_type = GPIO_INTR_DISABLE;

    if (gpio_config(&io) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    return WASI_GPIO_OK;
}

void
wasi_gpio_backend_digital_release(wasi_gpio_pin_t *pin)
{
    /* Best-effort: reset the pin to its default high-Z input state. */
    gpio_reset_pin((gpio_num_t)pin->pin_num);
}

static int
wasi_gpio_state_to_level(const wasi_gpio_pin_t *pin,
                         wasi_gpio_pin_state_t state)
{
    bool active = (state == WASI_GPIO_PIN_STATE_ACTIVE);
    if (pin->active_level == WASI_GPIO_ACTIVE_LOW)
        active = !active;
    return active ? 1 : 0;
}

static wasi_gpio_pin_state_t
wasi_gpio_level_to_state(const wasi_gpio_pin_t *pin, int level)
{
    bool high = (level != 0);
    bool active = (pin->active_level == WASI_GPIO_ACTIVE_LOW) ? !high : high;
    return active ? WASI_GPIO_PIN_STATE_ACTIVE : WASI_GPIO_PIN_STATE_INACTIVE;
}

wasi_gpio_error_t
wasi_gpio_backend_digital_write(wasi_gpio_pin_t *pin,
                                wasi_gpio_pin_state_t state)
{
    if (gpio_set_level((gpio_num_t)pin->pin_num,
                       wasi_gpio_state_to_level(pin, state))
        != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    return WASI_GPIO_OK;
}

wasi_gpio_error_t
wasi_gpio_backend_digital_read(wasi_gpio_pin_t *pin,
                               wasi_gpio_pin_state_t *out_state)
{
    int level = gpio_get_level((gpio_num_t)pin->pin_num);
    *out_state = wasi_gpio_level_to_state(pin, level);
    return WASI_GPIO_OK;
}

/* ---------------------------------------------- analog out via LEDC PWM */

#define WASI_GPIO_LEDC_TIMER LEDC_TIMER_0
#define WASI_GPIO_LEDC_MODE LEDC_LOW_SPEED_MODE
#define WASI_GPIO_LEDC_RESOLUTION LEDC_TIMER_13_BIT
#define WASI_GPIO_LEDC_FREQ_HZ 5000

static struct {
    bool in_use;
    int pin_num;
} g_ledc_channels[LEDC_CHANNEL_MAX];

static bool g_ledc_timer_inited;

static int
wasi_gpio_alloc_ledc_channel(int pin_num)
{
    for (int i = 0; i < LEDC_CHANNEL_MAX; i++) {
        if (!g_ledc_channels[i].in_use) {
            g_ledc_channels[i].in_use = true;
            g_ledc_channels[i].pin_num = pin_num;
            return i;
        }
    }
    return -1;
}

static void
wasi_gpio_free_ledc_channel(int channel)
{
    if (channel >= 0 && channel < LEDC_CHANNEL_MAX) {
        g_ledc_channels[channel].in_use = false;
        g_ledc_channels[channel].pin_num = -1;
    }
}

static wasi_gpio_error_t
wasi_gpio_ensure_ledc_timer(void)
{
    if (g_ledc_timer_inited)
        return WASI_GPIO_OK;
    ledc_timer_config_t t = {
        .speed_mode = WASI_GPIO_LEDC_MODE,
        .timer_num = WASI_GPIO_LEDC_TIMER,
        .duty_resolution = WASI_GPIO_LEDC_RESOLUTION,
        .freq_hz = WASI_GPIO_LEDC_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    if (ledc_timer_config(&t) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    g_ledc_timer_inited = true;
    return WASI_GPIO_OK;
}

static wasi_gpio_error_t
wasi_gpio_analog_out_configure(wasi_gpio_pin_t *pin)
{
    wasi_gpio_error_t err = wasi_gpio_ensure_ledc_timer();
    if (err != WASI_GPIO_OK)
        return err;

    int channel = wasi_gpio_alloc_ledc_channel(pin->pin_num);
    if (channel < 0)
        return WASI_GPIO_ALREADY_IN_USE;

    ledc_channel_config_t c = {
        .gpio_num = pin->pin_num,
        .speed_mode = WASI_GPIO_LEDC_MODE,
        .channel = channel,
        .timer_sel = WASI_GPIO_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
        .intr_type = LEDC_INTR_DISABLE,
    };
    if (ledc_channel_config(&c) != ESP_OK) {
        wasi_gpio_free_ledc_channel(channel);
        return WASI_GPIO_HARDWARE_FAULT;
    }
    /* Stash the channel + 1 (so 0 still encodes "no channel"). */
    pin->backend_ctx = (void *)(uintptr_t)(channel + 1);
    return WASI_GPIO_OK;
}

static void
wasi_gpio_analog_out_release(wasi_gpio_pin_t *pin)
{
    int channel = (int)((uintptr_t)pin->backend_ctx) - 1;
    if (channel >= 0) {
        ledc_stop(WASI_GPIO_LEDC_MODE, channel, 0);
        wasi_gpio_free_ledc_channel(channel);
    }
    pin->backend_ctx = NULL;
}

static wasi_gpio_error_t
wasi_gpio_analog_out_write(wasi_gpio_pin_t *pin, uint32_t value)
{
    int channel = (int)((uintptr_t)pin->backend_ctx) - 1;
    if (channel < 0)
        return WASI_GPIO_HARDWARE_FAULT;

    /* Scale u32 down to the 13-bit duty range, inverting for active-low. */
    uint32_t max_duty = (1u << WASI_GPIO_LEDC_RESOLUTION) - 1;
    uint32_t duty = (uint32_t)(((uint64_t)value * max_duty) / 0xFFFFFFFFu);
    if (pin->active_level == WASI_GPIO_ACTIVE_LOW)
        duty = max_duty - duty;

    if (ledc_set_duty(WASI_GPIO_LEDC_MODE, channel, duty) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    if (ledc_update_duty(WASI_GPIO_LEDC_MODE, channel) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    return WASI_GPIO_OK;
}

/* ------------------------------------------------------ analog in (ADC) */

#if WASI_GPIO_HAS_ADC_ONESHOT
typedef struct {
    adc_oneshot_unit_handle_t unit;
    adc_unit_t unit_id;
    adc_channel_t channel;
} wasi_gpio_adc_ctx_t;

static adc_oneshot_unit_handle_t g_adc_units[SOC_ADC_PERIPH_NUM];

static bool
wasi_gpio_pin_to_adc(int pin_num, adc_unit_t *out_unit, adc_channel_t *out_ch)
{
    /* ESP32-S3: ADC1 = GPIO1..10, ADC2 = GPIO11..20. Other targets: rely on
     * adc_oneshot_io_to_channel which is available on ESP-IDF 5.x. */
#if defined(CONFIG_IDF_TARGET_ESP32S3)
    if (pin_num >= 1 && pin_num <= 10) {
        *out_unit = ADC_UNIT_1;
        *out_ch = (adc_channel_t)(pin_num - 1);
        return true;
    }
    if (pin_num >= 11 && pin_num <= 20) {
        *out_unit = ADC_UNIT_2;
        *out_ch = (adc_channel_t)(pin_num - 11);
        return true;
    }
    return false;
#else
    return adc_oneshot_io_to_channel(pin_num, out_unit, out_ch) == ESP_OK;
#endif
}

static wasi_gpio_error_t
wasi_gpio_analog_in_configure(wasi_gpio_pin_t *pin)
{
    adc_unit_t unit;
    adc_channel_t ch;
    if (!wasi_gpio_pin_to_adc(pin->pin_num, &unit, &ch))
        return WASI_GPIO_PIN_MODE_NOT_AVAILABLE;

    if (g_adc_units[unit] == NULL) {
        adc_oneshot_unit_init_cfg_t cfg = {
            .unit_id = unit,
            .ulp_mode = ADC_ULP_MODE_DISABLE,
        };
        if (adc_oneshot_new_unit(&cfg, &g_adc_units[unit]) != ESP_OK)
            return WASI_GPIO_HARDWARE_FAULT;
    }

    adc_oneshot_chan_cfg_t chcfg = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    if (adc_oneshot_config_channel(g_adc_units[unit], ch, &chcfg) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;

    wasi_gpio_adc_ctx_t *ctx =
        (wasi_gpio_adc_ctx_t *)calloc(1, sizeof(*ctx));
    if (!ctx)
        return WASI_GPIO_OTHER;
    ctx->unit = g_adc_units[unit];
    ctx->unit_id = unit;
    ctx->channel = ch;
    pin->backend_ctx = ctx;
    return WASI_GPIO_OK;
}

static void
wasi_gpio_analog_in_release(wasi_gpio_pin_t *pin)
{
    if (pin->backend_ctx) {
        free(pin->backend_ctx);
        pin->backend_ctx = NULL;
    }
}

static wasi_gpio_error_t
wasi_gpio_analog_in_read(wasi_gpio_pin_t *pin, uint32_t *out_value)
{
    wasi_gpio_adc_ctx_t *ctx = pin->backend_ctx;
    if (!ctx)
        return WASI_GPIO_HARDWARE_FAULT;
    int raw = 0;
    if (adc_oneshot_read(ctx->unit, ctx->channel, &raw) != ESP_OK)
        return WASI_GPIO_HARDWARE_FAULT;
    /* Default bitwidth is 12 on ESP32-S3; scale to u32. */
    uint32_t r = (uint32_t)raw;
    if (r > 0xFFF)
        r = 0xFFF;
    if (pin->active_level == WASI_GPIO_ACTIVE_LOW)
        r = 0xFFF - r;
    *out_value = (uint32_t)(((uint64_t)r * 0xFFFFFFFFu) / 0xFFF);
    return WASI_GPIO_OK;
}
#else  /* !WASI_GPIO_HAS_ADC_ONESHOT */
static wasi_gpio_error_t
wasi_gpio_analog_in_configure(wasi_gpio_pin_t *pin)
{
    (void)pin;
    return WASI_GPIO_OPERATION_NOT_SUPPORTED;
}
static void
wasi_gpio_analog_in_release(wasi_gpio_pin_t *pin)
{
    (void)pin;
}
static wasi_gpio_error_t
wasi_gpio_analog_in_read(wasi_gpio_pin_t *pin, uint32_t *out_value)
{
    (void)pin;
    (void)out_value;
    return WASI_GPIO_OPERATION_NOT_SUPPORTED;
}
#endif

/* ---------------------------------------------------- analog dispatchers */

wasi_gpio_error_t
wasi_gpio_backend_analog_configure(wasi_gpio_pin_t *pin)
{
    switch (pin->mode) {
        case WASI_GPIO_PIN_MODE_OUT:
            return wasi_gpio_analog_out_configure(pin);
        case WASI_GPIO_PIN_MODE_IN:
            return wasi_gpio_analog_in_configure(pin);
        case WASI_GPIO_PIN_MODE_IN_OUT:
            /* The same pin cannot drive PWM and read ADC simultaneously on
             * ESP32-S3, so refuse this combination. */
            return WASI_GPIO_PIN_MODE_NOT_AVAILABLE;
        default:
            return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    }
}

void
wasi_gpio_backend_analog_release(wasi_gpio_pin_t *pin)
{
    if (pin->mode == WASI_GPIO_PIN_MODE_OUT)
        wasi_gpio_analog_out_release(pin);
    else if (pin->mode == WASI_GPIO_PIN_MODE_IN)
        wasi_gpio_analog_in_release(pin);
}

wasi_gpio_error_t
wasi_gpio_backend_analog_write_raw(wasi_gpio_pin_t *pin, uint32_t value)
{
    if (pin->mode == WASI_GPIO_PIN_MODE_IN)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    return wasi_gpio_analog_out_write(pin, value);
}

wasi_gpio_error_t
wasi_gpio_backend_analog_read_raw(wasi_gpio_pin_t *pin, uint32_t *out_value)
{
    if (pin->mode == WASI_GPIO_PIN_MODE_OUT)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    return wasi_gpio_analog_in_read(pin, out_value);
}

/* ----------------------------------------------------------------- delay */

void
wasi_gpio_backend_delay_ns(uint32_t ns)
{
    /* ESP-IDF doesn't ship a true ns-delay; round up to whole microseconds.
     * Per spec, blocking longer than requested is acceptable. */
    uint32_t us = (ns + 999) / 1000;
    if (us == 0)
        us = 1;
    esp_rom_delay_us(us);
}

void
wasi_gpio_backend_delay_us(uint32_t us)
{
    esp_rom_delay_us(us);
}

void
wasi_gpio_backend_delay_ms(uint32_t ms)
{
    /* Use vTaskDelay so the scheduler can run other tasks during long waits.
     * For sub-tick delays fall back to a busy wait. */
    TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks > 0)
        vTaskDelay(ticks);
    else
        esp_rom_delay_us(ms * 1000u);
}
