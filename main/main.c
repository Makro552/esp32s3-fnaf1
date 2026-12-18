#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_private/esp_clk.h"
#include "nvs_flash.h"

#include "lcd.h"
#include "input.h"
#include "audio.h"
#include "fnaf_assets.h"
#include "fnaf_engine.h"
#include "renderer.h"

static const char *TAG = "main";

static void logic_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "logic_task running on Core %d (100 Hz)", xPortGetCoreID());
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(10); // 100 Hz

    while (1) {
        int64_t now_us = esp_timer_get_time();
        InputEvent ev = input_poll(now_us);
        fnaf_engine_tick(now_us, &ev);
        vTaskDelayUntil(&last_wake, period);
    }
}

static void render_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "render_task running on Core %d (30 FPS DMA)", xPortGetCoreID());
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(33); // ~30 FPS

    RenderSnapshot snap;
    uint32_t frame_cnt = 0;
    uint32_t current_fps = 30;
    int64_t fps_timer_us = esp_timer_get_time();

    while (1) {
        fnaf_engine_get_snapshot(&snap);
        uint16_t *backbuf = lcd_get_backbuffer();
        renderer_draw_frame(backbuf, &snap, current_fps);
        lcd_present_async();

        frame_cnt++;
        int64_t now_us = esp_timer_get_time();
        if (now_us - fps_timer_us >= 1000000LL) {
            current_fps = frame_cnt;
            frame_cnt = 0;
            fps_timer_us = now_us;
        }

        vTaskDelayUntil(&last_wake, period);
    }
}

void app_main(void)
{
    esp_err_t nvs_ret = nvs_flash_init();
    if (nvs_ret == ESP_ERR_NVS_NO_FREE_PAGES || nvs_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_ret);

    ESP_LOGI(TAG, "=== FNaF 1 ESP32-S3 N16R8 Boot ===");
    ESP_LOGI(TAG, "CPU Freq: %d MHz", esp_clk_cpu_freq() / 1000000);
    ESP_LOGI(TAG, "Internal Free Heap: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    ESP_LOGI(TAG, "Octal PSRAM Size: %u MB (Free: %u KB)",
             (unsigned)(esp_psram_get_size() / (1024 * 1024)),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    lcd_init();
    input_init();
    fnaf_assets_init();
    audio_init();
    fnaf_engine_init();

    ESP_LOGI(TAG, "Post-init free memory: Internal SRAM %u KB, PSRAM %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    // Pin simulation to Core 0 and non-blocking DMA rendering to Core 1
    xTaskCreatePinnedToCore(logic_task,  "fnaf_logic",  6144, NULL, 5, NULL, 0);
    xTaskCreatePinnedToCore(render_task, "fnaf_render", 8192, NULL, 5, NULL, 1);
}
