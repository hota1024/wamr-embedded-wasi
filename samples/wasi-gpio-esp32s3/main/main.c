/*
 * Copyright (C) 2024 The WAMR Embedded WASI Authors.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#include <stdio.h>
#include <string.h>
#include <pthread.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "wasm_export.h"
#include "bh_platform.h"

#define LOG_TAG "wamr-gpio"

extern const uint8_t blink_wasm_start[] asm("_binary_blink_wasm_start");
extern const uint8_t blink_wasm_end[] asm("_binary_blink_wasm_end");

static void *
iwasm_task(void *arg)
{
    (void)arg;
    char error_buf[128];
    RuntimeInitArgs init_args = { 0 };
    init_args.mem_alloc_type = Alloc_With_Allocator;
    init_args.mem_alloc_option.allocator.malloc_func = (void *)os_malloc;
    init_args.mem_alloc_option.allocator.realloc_func = (void *)os_realloc;
    init_args.mem_alloc_option.allocator.free_func = (void *)os_free;

    if (!wasm_runtime_full_init(&init_args)) {
        ESP_LOGE(LOG_TAG, "wasm_runtime_full_init failed");
        return NULL;
    }

    uint32_t wasm_len = blink_wasm_end - blink_wasm_start;
    ESP_LOGI(LOG_TAG, "Loading %u bytes of wasm", (unsigned)wasm_len);

    wasm_module_t module = wasm_runtime_load((uint8_t *)blink_wasm_start,
                                             wasm_len, error_buf,
                                             sizeof(error_buf));
    if (!module) {
        ESP_LOGE(LOG_TAG, "load: %s", error_buf);
        goto destroy;
    }

    wasm_module_inst_t inst = wasm_runtime_instantiate(
        module, /*stack_size=*/16 * 1024, /*heap_size=*/16 * 1024, error_buf,
        sizeof(error_buf));
    if (!inst) {
        ESP_LOGE(LOG_TAG, "instantiate: %s", error_buf);
        goto unload;
    }

    /* Run main(). The wasm module loops forever blinking the LED. */
    if (!wasm_application_execute_main(inst, 0, NULL)) {
        const char *exc = wasm_runtime_get_exception(inst);
        ESP_LOGE(LOG_TAG, "main raised: %s", exc ? exc : "(null)");
    }

    wasm_runtime_deinstantiate(inst);
unload:
    wasm_runtime_unload(module);
destroy:
    wasm_runtime_destroy();
    return NULL;
}

void
app_main(void)
{
    pthread_t t;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_JOINABLE);
    pthread_attr_setstacksize(&attr, 8 * 1024);
    int rc = pthread_create(&t, &attr, iwasm_task, NULL);
    if (rc != 0) {
        ESP_LOGE(LOG_TAG, "pthread_create rc=%d", rc);
        return;
    }
    pthread_join(t, NULL);
}
