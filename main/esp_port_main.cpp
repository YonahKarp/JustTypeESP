#include "justtype/src/app.h"
#include "ble_keyboard.h"
#include "keyboard_input.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static void justtype_task(void *) {
    App app;
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    app.window_width = 854;
    app.window_height = 480;
#else
    app.window_width = 800;
    app.window_height = 480;
#endif

    if (!init_app(app)) {
        ESP_LOGE("justtype", "Application initialization failed");
        vTaskDelete(nullptr);
        return;
    }

    ESP_LOGI("justtype", "Editor initialized: %ldx%ld", (long)app.window_width, (long)app.window_height);
    run_app(app);
    shutdown_app(app);

    vTaskDelete(nullptr);
}

extern "C" void app_main(void) {
    // Leave internal DMA-capable RAM available for the Wi-Fi driver. General
    // allocations can use PSRAM; explicit internal/DMA allocations are unchanged.
    heap_caps_malloc_extmem_enable(0);
    if (!keyboard_input::init()) {
        ESP_LOGE("justtype", "Keyboard event queue allocation failed");
    } else if (!start_ble_keyboard()) {
        ESP_LOGW("justtype", "BLE keyboard unavailable; continuing without input");
    }
    constexpr uint32_t kTaskStackBytes = 32768;
    // RGB interrupts are allocated on the initializing core. Keep initialization
    // and LVGL rendering on core 1 so they do not contend from separate cores.
    xTaskCreatePinnedToCore(
        justtype_task,
        "justtype",
        kTaskStackBytes,
        nullptr,
        5,
        nullptr,
        1);
}
