/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>

#include "bh_platform.h"
#include "wasm_export.h"

#include "wasi_gpio.h"
#include "wasi_gpio_host.h"
#include "wasi_gpio_backend.h"

/* ----------------------------------------------------------------- handles */

#define WASI_GPIO_MAX_HANDLES 32

typedef struct {
    bool in_use;
    wasi_gpio_pin_t pin;
} wasi_gpio_slot_t;

typedef struct {
    korp_mutex lock;
    wasi_gpio_slot_t slots[WASI_GPIO_MAX_HANDLES];
} wasi_gpio_ctx_t;

static void *g_wasi_gpio_key;

static void
wasi_gpio_ctx_destroy(wasi_gpio_ctx_t *ctx)
{
    if (!ctx)
        return;
    for (uint32_t i = 0; i < WASI_GPIO_MAX_HANDLES; i++) {
        if (ctx->slots[i].in_use) {
            if (ctx->slots[i].pin.is_analog)
                wasi_gpio_backend_analog_release(&ctx->slots[i].pin);
            else
                wasi_gpio_backend_digital_release(&ctx->slots[i].pin);
            ctx->slots[i].in_use = false;
        }
    }
    os_mutex_destroy(&ctx->lock);
    wasm_runtime_free(ctx);
}

static void
wasi_gpio_ctx_dtor(wasm_module_inst_t inst, void *ctx)
{
    (void)inst;
    wasi_gpio_ctx_destroy((wasi_gpio_ctx_t *)ctx);
}

static wasi_gpio_ctx_t *
wasi_gpio_ctx_new(void)
{
    wasi_gpio_ctx_t *ctx = wasm_runtime_malloc(sizeof(*ctx));
    if (!ctx)
        return NULL;
    memset(ctx, 0, sizeof(*ctx));
    if (os_mutex_init(&ctx->lock)) {
        wasm_runtime_free(ctx);
        return NULL;
    }
    return ctx;
}

static wasi_gpio_ctx_t *
wasi_gpio_ctx_get(wasm_module_inst_t inst)
{
    wasi_gpio_ctx_t *ctx = wasm_runtime_get_context(inst, g_wasi_gpio_key);
    if (ctx)
        return ctx;
    wasi_gpio_ctx_t *fresh = wasi_gpio_ctx_new();
    if (!fresh)
        return NULL;
    /* Race-free publish: set_context_spread will keep our value if no other
     * thread beat us to it. */
    wasm_runtime_set_context_spread(inst, g_wasi_gpio_key, fresh);
    ctx = wasm_runtime_get_context(inst, g_wasi_gpio_key);
    if (ctx != fresh)
        wasi_gpio_ctx_destroy(fresh);
    return ctx;
}

/* Returns 0 on failure (invalid handle = 0 sentinel). */
static uint32_t
wasi_gpio_alloc_handle(wasi_gpio_ctx_t *ctx, const wasi_gpio_pin_t *pin)
{
    os_mutex_lock(&ctx->lock);
    for (uint32_t i = 0; i < WASI_GPIO_MAX_HANDLES; i++) {
        if (!ctx->slots[i].in_use) {
            ctx->slots[i].in_use = true;
            ctx->slots[i].pin = *pin;
            os_mutex_unlock(&ctx->lock);
            return i + 1; /* 1-based so 0 is an invalid handle */
        }
    }
    os_mutex_unlock(&ctx->lock);
    return 0;
}

static wasi_gpio_pin_t *
wasi_gpio_lookup(wasi_gpio_ctx_t *ctx, uint32_t handle)
{
    if (handle == 0 || handle > WASI_GPIO_MAX_HANDLES)
        return NULL;
    if (!ctx->slots[handle - 1].in_use)
        return NULL;
    return &ctx->slots[handle - 1].pin;
}

static void
wasi_gpio_release_handle(wasi_gpio_ctx_t *ctx, uint32_t handle, bool analog)
{
    os_mutex_lock(&ctx->lock);
    if (handle == 0 || handle > WASI_GPIO_MAX_HANDLES
        || !ctx->slots[handle - 1].in_use) {
        os_mutex_unlock(&ctx->lock);
        return;
    }
    wasi_gpio_pin_t *pin = &ctx->slots[handle - 1].pin;
    if (analog)
        wasi_gpio_backend_analog_release(pin);
    else
        wasi_gpio_backend_digital_release(pin);
    ctx->slots[handle - 1].in_use = false;
    os_mutex_unlock(&ctx->lock);
}

/* ------------------------------------------------- flag → config helpers */

static void
wasi_gpio_apply_digital_flags(uint32_t flags, wasi_gpio_pin_t *pin)
{
    if (flags & WASI_GPIO_FLAG_ACTIVE_LOW)
        pin->active_level = WASI_GPIO_ACTIVE_LOW;
    else
        pin->active_level = WASI_GPIO_ACTIVE_HIGH;

    if (flags & WASI_GPIO_FLAG_PULL_UP)
        pin->pull = WASI_GPIO_PULL_UP;
    else if (flags & WASI_GPIO_FLAG_PULL_DOWN)
        pin->pull = WASI_GPIO_PULL_DOWN;
    else
        pin->pull = WASI_GPIO_PULL_NONE;
}

static wasi_gpio_error_t
wasi_gpio_acquire_digital(wasm_exec_env_t exec_env, const char *label,
                          uint32_t flags, wasi_gpio_pin_mode_t mode,
                          uint32_t *out_handle)
{
    wasm_module_inst_t inst = get_module_inst(exec_env);
    wasi_gpio_ctx_t *ctx = wasi_gpio_ctx_get(inst);
    if (!ctx)
        return WASI_GPIO_OTHER;

    if (out_handle)
        *out_handle = 0;

    int pin_num;
    if (!wasi_gpio_backend_parse_label(label, &pin_num))
        return WASI_GPIO_UNDEFINED_PIN_LABEL;

    wasi_gpio_pin_t pin = { 0 };
    pin.pin_num = pin_num;
    pin.mode = mode;
    pin.is_analog = false;
    wasi_gpio_apply_digital_flags(flags, &pin);

    wasi_gpio_error_t err = wasi_gpio_backend_digital_configure(&pin);
    if (err != WASI_GPIO_OK)
        return err;

    uint32_t h = wasi_gpio_alloc_handle(ctx, &pin);
    if (h == 0) {
        wasi_gpio_backend_digital_release(&pin);
        return WASI_GPIO_ALREADY_IN_USE;
    }
    if (out_handle)
        *out_handle = h;
    return WASI_GPIO_OK;
}

static wasi_gpio_error_t
wasi_gpio_acquire_analog(wasm_exec_env_t exec_env, const char *label,
                         uint32_t flags, wasi_gpio_pin_mode_t mode,
                         uint32_t *out_handle)
{
    wasm_module_inst_t inst = get_module_inst(exec_env);
    wasi_gpio_ctx_t *ctx = wasi_gpio_ctx_get(inst);
    if (!ctx)
        return WASI_GPIO_OTHER;

    if (out_handle)
        *out_handle = 0;

    int pin_num;
    if (!wasi_gpio_backend_parse_label(label, &pin_num))
        return WASI_GPIO_UNDEFINED_PIN_LABEL;

    wasi_gpio_pin_t pin = { 0 };
    pin.pin_num = pin_num;
    pin.mode = mode;
    pin.is_analog = true;
    /* analog-flags only carries active-high/active-low in the spec. */
    pin.active_level = (flags & WASI_GPIO_FLAG_ACTIVE_LOW)
                           ? WASI_GPIO_ACTIVE_LOW
                           : WASI_GPIO_ACTIVE_HIGH;
    pin.pull = WASI_GPIO_PULL_NONE;

    wasi_gpio_error_t err = wasi_gpio_backend_analog_configure(&pin);
    if (err != WASI_GPIO_OK)
        return err;

    uint32_t h = wasi_gpio_alloc_handle(ctx, &pin);
    if (h == 0) {
        wasi_gpio_backend_analog_release(&pin);
        return WASI_GPIO_ALREADY_IN_USE;
    }
    if (out_handle)
        *out_handle = h;
    return WASI_GPIO_OK;
}

/* ---------- digital constructors / drops ---------- */

static int32_t
wasi_gpio_w_get_digital_in(wasm_exec_env_t exec_env, const char *label,
                           uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_digital(exec_env, label, flags,
                                              WASI_GPIO_PIN_MODE_IN,
                                              out_handle);
}

static int32_t
wasi_gpio_w_get_digital_out(wasm_exec_env_t exec_env, const char *label,
                            uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_digital(exec_env, label, flags,
                                              WASI_GPIO_PIN_MODE_OUT,
                                              out_handle);
}

static int32_t
wasi_gpio_w_get_digital_in_out(wasm_exec_env_t exec_env, const char *label,
                               uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_digital(exec_env, label, flags,
                                              WASI_GPIO_PIN_MODE_IN_OUT,
                                              out_handle);
}

static void
wasi_gpio_w_drop_digital(wasm_exec_env_t exec_env, uint32_t handle)
{
    wasi_gpio_ctx_t *ctx =
        wasi_gpio_ctx_get(get_module_inst(exec_env));
    if (ctx)
        wasi_gpio_release_handle(ctx, handle, false);
}

/* ---------- digital read/write ---------- */

static wasi_gpio_pin_t *
wasi_gpio_lookup_kind(wasm_exec_env_t exec_env, uint32_t handle, bool analog)
{
    wasi_gpio_ctx_t *ctx =
        wasi_gpio_ctx_get(get_module_inst(exec_env));
    if (!ctx)
        return NULL;
    wasi_gpio_pin_t *pin = wasi_gpio_lookup(ctx, handle);
    if (!pin || pin->is_analog != analog)
        return NULL;
    return pin;
}

static int32_t
wasi_gpio_w_set_state(wasm_exec_env_t exec_env, uint32_t h, uint32_t state)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, false);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    if (pin->mode == WASI_GPIO_PIN_MODE_IN)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    return (int32_t)wasi_gpio_backend_digital_write(
        pin, (wasi_gpio_pin_state_t)state);
}

static int32_t
wasi_gpio_w_set_active(wasm_exec_env_t exec_env, uint32_t h)
{
    return wasi_gpio_w_set_state(exec_env, h, WASI_GPIO_PIN_STATE_ACTIVE);
}

static int32_t
wasi_gpio_w_set_inactive(wasm_exec_env_t exec_env, uint32_t h)
{
    return wasi_gpio_w_set_state(exec_env, h, WASI_GPIO_PIN_STATE_INACTIVE);
}

static int32_t
wasi_gpio_w_toggle(wasm_exec_env_t exec_env, uint32_t h)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, false);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    if (pin->mode == WASI_GPIO_PIN_MODE_IN)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    /* For pure outputs we don't have a guaranteed read-back; track state
     * software-side. We piggy-back on `pin->backend_ctx` low bit. */
    uintptr_t cur = (uintptr_t)pin->backend_ctx;
    wasi_gpio_pin_state_t next =
        (cur & 1) ? WASI_GPIO_PIN_STATE_ACTIVE : WASI_GPIO_PIN_STATE_INACTIVE;
    wasi_gpio_error_t err = wasi_gpio_backend_digital_write(pin, next);
    if (err == WASI_GPIO_OK)
        pin->backend_ctx = (void *)(uintptr_t)((cur & ~(uintptr_t)1)
                                               | (next == WASI_GPIO_PIN_STATE_INACTIVE
                                                      ? 1u
                                                      : 0u));
    return (int32_t)err;
}

static int32_t
wasi_gpio_w_read(wasm_exec_env_t exec_env, uint32_t h, uint8_t *out_state)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, false);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    if (pin->mode == WASI_GPIO_PIN_MODE_OUT)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    wasi_gpio_pin_state_t s;
    wasi_gpio_error_t err = wasi_gpio_backend_digital_read(pin, &s);
    if (err == WASI_GPIO_OK && out_state)
        *out_state = (uint8_t)s;
    return (int32_t)err;
}

static int32_t
wasi_gpio_w_is_active(wasm_exec_env_t exec_env, uint32_t h, uint8_t *out_bool)
{
    uint8_t s;
    int32_t err = wasi_gpio_w_read(exec_env, h, &s);
    if (err == WASI_GPIO_OK && out_bool)
        *out_bool = (s == WASI_GPIO_PIN_STATE_ACTIVE) ? 1 : 0;
    return err;
}

static int32_t
wasi_gpio_w_is_inactive(wasm_exec_env_t exec_env, uint32_t h, uint8_t *out_bool)
{
    uint8_t s;
    int32_t err = wasi_gpio_w_read(exec_env, h, &s);
    if (err == WASI_GPIO_OK && out_bool)
        *out_bool = (s == WASI_GPIO_PIN_STATE_INACTIVE) ? 1 : 0;
    return err;
}

/* ---------- get-config (digital) ---------- */

static int32_t
wasi_gpio_w_get_config_digital(wasm_exec_env_t exec_env, uint32_t h,
                               char *label_buf, uint32_t label_buf_size,
                               uint32_t *out_label_len, uint8_t *out_pin_mode,
                               uint8_t *out_active_level,
                               uint8_t *out_pull_resistor)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, false);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    char tmp[16];
    int n = snprintf(tmp, sizeof(tmp), "%d", pin->pin_num);
    if (n < 0)
        n = 0;
    if (out_label_len)
        *out_label_len = (uint32_t)n;
    if (label_buf && label_buf_size > 0) {
        uint32_t copy = (uint32_t)n < label_buf_size ? (uint32_t)n
                                                     : label_buf_size;
        memcpy(label_buf, tmp, copy);
    }
    if (out_pin_mode)
        *out_pin_mode = (uint8_t)pin->mode;
    if (out_active_level)
        *out_active_level = (uint8_t)pin->active_level;
    if (out_pull_resistor)
        *out_pull_resistor = (uint8_t)pin->pull;
    return WASI_GPIO_OK;
}

/* ---------- watch-* (digital) ---------- */

static int32_t
wasi_gpio_w_watch_for_ready_dummy(wasm_exec_env_t exec_env, uint32_t h)
{
    (void)exec_env;
    (void)h;
    /* Returns a pollable handle; we have no wasi:io/poll backend so we hand
     * back 0 (invalid) — callers should not rely on it. */
    return 0;
}

static int32_t
wasi_gpio_w_watch_unimpl_one(wasm_exec_env_t exec_env, uint32_t h,
                             uint32_t *out_pollable)
{
    (void)exec_env;
    (void)h;
    if (out_pollable)
        *out_pollable = 0;
    return WASI_GPIO_OPERATION_NOT_SUPPORTED;
}

static int32_t
wasi_gpio_w_watch_unimpl_two(wasm_exec_env_t exec_env, uint32_t h, uint32_t a,
                             uint32_t *out_pollable)
{
    (void)exec_env;
    (void)h;
    (void)a;
    if (out_pollable)
        *out_pollable = 0;
    return WASI_GPIO_OPERATION_NOT_SUPPORTED;
}

static int32_t
wasi_gpio_w_watch_unimpl_two_f(wasm_exec_env_t exec_env, uint32_t h, float v,
                               uint32_t *out_pollable)
{
    (void)exec_env;
    (void)h;
    (void)v;
    if (out_pollable)
        *out_pollable = 0;
    return WASI_GPIO_OPERATION_NOT_SUPPORTED;
}

/* ---------- analog ---------- */

static int32_t
wasi_gpio_w_get_analog_in(wasm_exec_env_t exec_env, const char *label,
                          uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_analog(exec_env, label, flags,
                                             WASI_GPIO_PIN_MODE_IN, out_handle);
}

static int32_t
wasi_gpio_w_get_analog_out(wasm_exec_env_t exec_env, const char *label,
                           uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_analog(exec_env, label, flags,
                                             WASI_GPIO_PIN_MODE_OUT,
                                             out_handle);
}

static int32_t
wasi_gpio_w_get_analog_in_out(wasm_exec_env_t exec_env, const char *label,
                              uint32_t flags, uint32_t *out_handle)
{
    return (int32_t)wasi_gpio_acquire_analog(exec_env, label, flags,
                                             WASI_GPIO_PIN_MODE_IN_OUT,
                                             out_handle);
}

static void
wasi_gpio_w_drop_analog(wasm_exec_env_t exec_env, uint32_t handle)
{
    wasi_gpio_ctx_t *ctx =
        wasi_gpio_ctx_get(get_module_inst(exec_env));
    if (ctx)
        wasi_gpio_release_handle(ctx, handle, true);
}

static int32_t
wasi_gpio_w_analog_set_value_raw(wasm_exec_env_t exec_env, uint32_t h,
                                 uint32_t value)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, true);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    if (pin->mode == WASI_GPIO_PIN_MODE_IN)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    return (int32_t)wasi_gpio_backend_analog_write_raw(pin, value);
}

static int32_t
wasi_gpio_w_analog_set_value(wasm_exec_env_t exec_env, uint32_t h, float value)
{
    if (value < 0.0f)
        value = 0.0f;
    else if (value > 1.0f)
        value = 1.0f;
    double scaled = (double)value * (double)0xFFFFFFFFu;
    uint32_t raw = (uint32_t)scaled;
    return wasi_gpio_w_analog_set_value_raw(exec_env, h, raw);
}

static int32_t
wasi_gpio_w_analog_read_raw(wasm_exec_env_t exec_env, uint32_t h,
                            uint32_t *out_value)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, true);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    if (pin->mode == WASI_GPIO_PIN_MODE_OUT)
        return WASI_GPIO_PIN_MODE_NOT_ALLOWED;
    uint32_t v = 0;
    wasi_gpio_error_t err = wasi_gpio_backend_analog_read_raw(pin, &v);
    if (err == WASI_GPIO_OK && out_value)
        *out_value = v;
    return (int32_t)err;
}

static int32_t
wasi_gpio_w_analog_read(wasm_exec_env_t exec_env, uint32_t h, float *out_value)
{
    uint32_t raw = 0;
    int32_t err = wasi_gpio_w_analog_read_raw(exec_env, h, &raw);
    if (err == WASI_GPIO_OK && out_value)
        *out_value = (float)((double)raw / (double)0xFFFFFFFFu);
    return err;
}

static int32_t
wasi_gpio_w_get_config_analog(wasm_exec_env_t exec_env, uint32_t h,
                              char *label_buf, uint32_t label_buf_size,
                              uint32_t *out_label_len, uint8_t *out_pin_mode)
{
    wasi_gpio_pin_t *pin = wasi_gpio_lookup_kind(exec_env, h, true);
    if (!pin)
        return WASI_GPIO_HARDWARE_FAULT;
    char tmp[16];
    int n = snprintf(tmp, sizeof(tmp), "%d", pin->pin_num);
    if (n < 0)
        n = 0;
    if (out_label_len)
        *out_label_len = (uint32_t)n;
    if (label_buf && label_buf_size > 0) {
        uint32_t copy = (uint32_t)n < label_buf_size ? (uint32_t)n
                                                     : label_buf_size;
        memcpy(label_buf, tmp, copy);
    }
    if (out_pin_mode)
        *out_pin_mode = (uint8_t)pin->mode;
    return WASI_GPIO_OK;
}

/* ---------- delay ---------- */

static void
wasi_gpio_w_delay_ns(wasm_exec_env_t exec_env, uint32_t ns)
{
    (void)exec_env;
    wasi_gpio_backend_delay_ns(ns);
}
static void
wasi_gpio_w_delay_us(wasm_exec_env_t exec_env, uint32_t us)
{
    (void)exec_env;
    wasi_gpio_backend_delay_us(us);
}
static void
wasi_gpio_w_delay_ms(wasm_exec_env_t exec_env, uint32_t ms)
{
    (void)exec_env;
    wasi_gpio_backend_delay_ms(ms);
}

/* ----------------------------------------------- native symbol tables */

/* clang-format off */
#define REG(name, fn, sig) { name, (void *)fn, sig, NULL }
/* clang-format on */

static NativeSymbol g_native_symbols_digital[] = {
    /* Constructors (WAMR extension) */
    REG("get-digital-in", wasi_gpio_w_get_digital_in, "($i*)i"),
    REG("get-digital-out", wasi_gpio_w_get_digital_out, "($i*)i"),
    REG("get-digital-in-out", wasi_gpio_w_get_digital_in_out, "($i*)i"),

    /* Resource drops */
    REG("[resource-drop]digital-in-pin", wasi_gpio_w_drop_digital, "(i)"),
    REG("[resource-drop]digital-out-pin", wasi_gpio_w_drop_digital, "(i)"),
    REG("[resource-drop]digital-in-out-pin", wasi_gpio_w_drop_digital, "(i)"),

    /* digital-out-pin */
    REG("[method]digital-out-pin.get-config", wasi_gpio_w_get_config_digital,
        "(i*~***)i"),
    REG("[method]digital-out-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]digital-out-pin.set-state", wasi_gpio_w_set_state, "(ii)i"),
    REG("[method]digital-out-pin.set-active", wasi_gpio_w_set_active, "(i)i"),
    REG("[method]digital-out-pin.set-inactive", wasi_gpio_w_set_inactive,
        "(i)i"),
    REG("[method]digital-out-pin.toggle", wasi_gpio_w_toggle, "(i)i"),

    /* digital-in-pin */
    REG("[method]digital-in-pin.get-config", wasi_gpio_w_get_config_digital,
        "(i*~***)i"),
    REG("[method]digital-in-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]digital-in-pin.read", wasi_gpio_w_read, "(i*)i"),
    REG("[method]digital-in-pin.is-active", wasi_gpio_w_is_active, "(i*)i"),
    REG("[method]digital-in-pin.is-inactive", wasi_gpio_w_is_inactive, "(i*)i"),
    REG("[method]digital-in-pin.watch-state", wasi_gpio_w_watch_unimpl_two,
        "(ii*)i"),
    REG("[method]digital-in-pin.watch-active", wasi_gpio_w_watch_unimpl_one,
        "(i*)i"),
    REG("[method]digital-in-pin.watch-inactive", wasi_gpio_w_watch_unimpl_one,
        "(i*)i"),
    REG("[method]digital-in-pin.watch-falling-edge",
        wasi_gpio_w_watch_unimpl_one, "(i*)i"),
    REG("[method]digital-in-pin.watch-rising-edge",
        wasi_gpio_w_watch_unimpl_one, "(i*)i"),

    /* digital-in-out-pin (combination) */
    REG("[method]digital-in-out-pin.get-config", wasi_gpio_w_get_config_digital,
        "(i*~***)i"),
    REG("[method]digital-in-out-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]digital-in-out-pin.set-state", wasi_gpio_w_set_state, "(ii)i"),
    REG("[method]digital-in-out-pin.set-active", wasi_gpio_w_set_active,
        "(i)i"),
    REG("[method]digital-in-out-pin.set-inactive", wasi_gpio_w_set_inactive,
        "(i)i"),
    REG("[method]digital-in-out-pin.toggle", wasi_gpio_w_toggle, "(i)i"),
    REG("[method]digital-in-out-pin.read", wasi_gpio_w_read, "(i*)i"),
    REG("[method]digital-in-out-pin.is-active", wasi_gpio_w_is_active, "(i*)i"),
    REG("[method]digital-in-out-pin.is-inactive", wasi_gpio_w_is_inactive,
        "(i*)i"),
    REG("[method]digital-in-out-pin.watch-state", wasi_gpio_w_watch_unimpl_two,
        "(ii*)i"),
    REG("[method]digital-in-out-pin.watch-active", wasi_gpio_w_watch_unimpl_one,
        "(i*)i"),
    REG("[method]digital-in-out-pin.watch-inactive",
        wasi_gpio_w_watch_unimpl_one, "(i*)i"),
    REG("[method]digital-in-out-pin.watch-falling-edge",
        wasi_gpio_w_watch_unimpl_one, "(i*)i"),
    REG("[method]digital-in-out-pin.watch-rising-edge",
        wasi_gpio_w_watch_unimpl_one, "(i*)i"),
};

static NativeSymbol g_native_symbols_analog[] = {
    REG("get-analog-in", wasi_gpio_w_get_analog_in, "($i*)i"),
    REG("get-analog-out", wasi_gpio_w_get_analog_out, "($i*)i"),
    REG("get-analog-in-out", wasi_gpio_w_get_analog_in_out, "($i*)i"),

    REG("[resource-drop]analog-in-pin", wasi_gpio_w_drop_analog, "(i)"),
    REG("[resource-drop]analog-out-pin", wasi_gpio_w_drop_analog, "(i)"),
    REG("[resource-drop]analog-in-out-pin", wasi_gpio_w_drop_analog, "(i)"),

    REG("[method]analog-out-pin.get-config", wasi_gpio_w_get_config_analog,
        "(i*~**)i"),
    REG("[method]analog-out-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]analog-out-pin.set-value-raw", wasi_gpio_w_analog_set_value_raw,
        "(ii)i"),
    REG("[method]analog-out-pin.set-value", wasi_gpio_w_analog_set_value,
        "(if)i"),

    REG("[method]analog-in-pin.get-config", wasi_gpio_w_get_config_analog,
        "(i*~**)i"),
    REG("[method]analog-in-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]analog-in-pin.read-raw", wasi_gpio_w_analog_read_raw, "(i*)i"),
    REG("[method]analog-in-pin.read", wasi_gpio_w_analog_read, "(i*)i"),
    REG("[method]analog-in-pin.watch-above-raw", wasi_gpio_w_watch_unimpl_two,
        "(ii*)i"),
    REG("[method]analog-in-pin.watch-above", wasi_gpio_w_watch_unimpl_two_f,
        "(if*)i"),
    REG("[method]analog-in-pin.watch-below-raw", wasi_gpio_w_watch_unimpl_two,
        "(ii*)i"),
    REG("[method]analog-in-pin.watch-below", wasi_gpio_w_watch_unimpl_two_f,
        "(if*)i"),

    REG("[method]analog-in-out-pin.get-config", wasi_gpio_w_get_config_analog,
        "(i*~**)i"),
    REG("[method]analog-in-out-pin.watch-for-ready",
        wasi_gpio_w_watch_for_ready_dummy, "(i)i"),
    REG("[method]analog-in-out-pin.set-value-raw",
        wasi_gpio_w_analog_set_value_raw, "(ii)i"),
    REG("[method]analog-in-out-pin.set-value", wasi_gpio_w_analog_set_value,
        "(if)i"),
    REG("[method]analog-in-out-pin.read-raw", wasi_gpio_w_analog_read_raw,
        "(i*)i"),
    REG("[method]analog-in-out-pin.read", wasi_gpio_w_analog_read, "(i*)i"),
    REG("[method]analog-in-out-pin.watch-above-raw",
        wasi_gpio_w_watch_unimpl_two, "(ii*)i"),
    REG("[method]analog-in-out-pin.watch-above", wasi_gpio_w_watch_unimpl_two_f,
        "(if*)i"),
    REG("[method]analog-in-out-pin.watch-below-raw",
        wasi_gpio_w_watch_unimpl_two, "(ii*)i"),
    REG("[method]analog-in-out-pin.watch-below", wasi_gpio_w_watch_unimpl_two_f,
        "(if*)i"),
};

static NativeSymbol g_native_symbols_delay[] = {
    REG("delay-ns", wasi_gpio_w_delay_ns, "(i)"),
    REG("delay-us", wasi_gpio_w_delay_us, "(i)"),
    REG("delay-ms", wasi_gpio_w_delay_ms, "(i)"),
};

uint32_t
get_wasi_gpio_digital_export_apis(NativeSymbol **p)
{
    *p = g_native_symbols_digital;
    return sizeof(g_native_symbols_digital) / sizeof(NativeSymbol);
}

uint32_t
get_wasi_gpio_analog_export_apis(NativeSymbol **p)
{
    *p = g_native_symbols_analog;
    return sizeof(g_native_symbols_analog) / sizeof(NativeSymbol);
}

uint32_t
get_wasi_gpio_delay_export_apis(NativeSymbol **p)
{
    *p = g_native_symbols_delay;
    return sizeof(g_native_symbols_delay) / sizeof(NativeSymbol);
}

bool
wasi_gpio_initialize(void)
{
    g_wasi_gpio_key = wasm_runtime_create_context_key(wasi_gpio_ctx_dtor);
    return g_wasi_gpio_key != NULL;
}

void
wasi_gpio_destroy(void)
{
    if (g_wasi_gpio_key) {
        wasm_runtime_destroy_context_key(g_wasi_gpio_key);
        g_wasi_gpio_key = NULL;
    }
}
