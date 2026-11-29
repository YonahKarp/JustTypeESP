#include "justtype/platforms/platform.h"
#include "keyboard_input.h"
#include "keyboard_timing.h"
#include "backlight.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <string>
#include <sys/stat.h>
#include <sys/time.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_partition.h"
#include "esp_vfs_fat.h"
#include "wear_levelling.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "lvgl.h"
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
#include "boards/er_tft050_9.h"
#include "boards/er_tft050_9_rotation.h"
#endif

namespace platform {
namespace {

#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
constexpr int LCD_H_RES = er_tft050_9::native_width;
constexpr int LCD_V_RES = er_tft050_9::native_height;
constexpr int UI_H_RES = er_tft050_9::width;
constexpr int UI_V_RES = er_tft050_9::height;
constexpr int LCD_BKLT_GPIO = er_tft050_9::backlight_gpio;
void *g_scanout[2] = {};
void *g_landscape_buffer = nullptr;
unsigned g_next_scanout = 1;
er_tft050_9::DamageRect g_damage[32];
unsigned g_damage_count = 0;
bool g_damage_full = false;

void add_damage(const lv_area_t *area) {
    if (g_damage_full) return;
    if (!area || g_damage_count == 32) {
        g_damage_count = 1;
        g_damage[0] = {0, 0, UI_H_RES - 1, UI_V_RES - 1};
        g_damage_full = true;
    } else {
        g_damage[g_damage_count++] = {area->x1, area->y1, area->x2, area->y2};
    }
}
#else
constexpr int LCD_H_RES = 800;
constexpr int LCD_V_RES = 480;
constexpr int UI_H_RES = LCD_H_RES;
constexpr int UI_V_RES = LCD_V_RES;
constexpr int LCD_BKLT_GPIO = 2;
#endif

// Prototype clock: November 7, 2026, 8:56:09 PM America/New_York.
// Each boot starts here; replace with the battery-backed RTC when available.
constexpr time_t kBaseStartupTime = 1794102969;
constexpr const char *kLocalTimezone = "EST5EDT,M3.2.0/2,M11.1.0/2";

static const char *TAG = "platform_esp";

lv_display_t *g_display = nullptr;
lv_indev_t *g_keyboard = nullptr;
esp_lcd_panel_handle_t g_panel = nullptr;
esp_timer_handle_t g_tick_timer = nullptr;
std::string g_clipboard;
PlatformEvent g_last_event {};
wl_handle_t g_documents_wl = WL_INVALID_HANDLE;
SemaphoreHandle_t g_frame_complete = nullptr;
DRAM_ATTR StaticSemaphore_t g_frame_complete_storage;
uint32_t g_frame_sequence = 0;

struct AnimationTrace {
    const char *name = nullptr;
    int64_t started_us = 0, refresh_us = 0, wait_us = 0;
    int64_t refresh_started_us = 0, refresh_wait_before_us = 0;
    int64_t layout_us = 0, draw_started_us = 0;
    int64_t previous_present_us = 0, max_gap_us = 0, first_present_us = 0;
    uint32_t frames = 0, refresh_frames_before = 0;
    bool finish_requested = false, finish_presented = false;
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    int64_t rotate_us = 0, mirror_us = 0;
#endif
} g_animation_trace;

void animation_refresh_event(lv_event_t *event) {
    auto &trace = g_animation_trace;
    if (!trace.name) return;
    if (lv_event_get_code(event) == LV_EVENT_REFR_START) {
        trace.refresh_started_us = esp_timer_get_time();
        trace.refresh_wait_before_us = trace.wait_us;
        trace.refresh_frames_before = trace.frames;
    } else if (lv_event_get_code(event) == LV_EVENT_RENDER_START) {
        trace.draw_started_us = esp_timer_get_time();
        trace.layout_us += trace.draw_started_us - trace.refresh_started_us;
    } else if (lv_event_get_code(event) == LV_EVENT_REFR_READY &&
               trace.frames != trace.refresh_frames_before) {
        // Layout, drawing and direct-buffer copies, excluding the LCD wait.
        trace.refresh_us += esp_timer_get_time() - trace.refresh_started_us -
                            (trace.wait_us - trace.refresh_wait_before_us);
    }
}

void lvgl_tick_cb(void *) {
    lv_tick_inc(2);
}

// In bounce mode this callback runs after the driver has finished reading a
// framebuffer and selected the source for the next frame.
bool IRAM_ATTR frame_complete_cb(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *) {
    __atomic_fetch_add(&g_frame_sequence, 1, __ATOMIC_RELAXED);
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(g_frame_complete, &woken);
    return woken == pdTRUE;
}

void lvgl_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    add_damage(area);
#else
    (void)area;
#endif
    // LVGL direct mode may flush multiple invalidated areas in one refresh.
    // Present only after the last area has been rendered into the back buffer.
    if (lv_display_flush_is_last(disp)) {
        int64_t wait_started_us = g_animation_trace.name ? esp_timer_get_time() : 0;
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
        const int64_t rotate_started_us = esp_timer_get_time();
        // DIRECT mode keeps a complete landscape image but renders only damage.
        // Rotate those regions into the free native scanout buffer, pixel-exact.
        void *native = g_scanout[g_next_scanout];
        const int source_stride = lv_draw_buf_width_to_stride(UI_H_RES, LV_COLOR_FORMAT_RGB565) / 2;
        for (unsigned i = 0; i < g_damage_count; ++i)
            er_tft050_9::rotate_damage90(reinterpret_cast<const uint16_t *>(px_map),
                static_cast<uint16_t *>(native), UI_H_RES, UI_V_RES, source_stride, LCD_H_RES, g_damage[i]);
        if (g_animation_trace.name) g_animation_trace.rotate_us += esp_timer_get_time() - rotate_started_us;
        wait_started_us = g_animation_trace.name ? esp_timer_get_time() : 0;
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(g_panel, 0, 0, LCD_H_RES, LCD_V_RES, native));
#else
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(g_panel, 0, 0, LCD_H_RES, LCD_V_RES, px_map));
#endif
        // A callback after this snapshot guarantees the driver has selected
        // the submitted buffer, even if a frame ended during draw_bitmap().
        uint32_t sequence = __atomic_load_n(&g_frame_sequence, __ATOMIC_RELAXED);
        while (__atomic_load_n(&g_frame_sequence, __ATOMIC_RELAXED) == sequence) {
            if (xSemaphoreTake(g_frame_complete, pdMS_TO_TICKS(1000)) != pdTRUE) {
                ESP_LOGE(TAG, "Timed out waiting for LCD framebuffer completion");
                // Never let LVGL reuse a framebuffer while its ownership is unknown.
                continue;
            }
        }
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
        const int64_t mirror_started_us = esp_timer_get_time();
        if (g_animation_trace.name) g_animation_trace.wait_us += mirror_started_us - wait_started_us;
        // Frame completion makes the old scanout safe to write. Keep it in sync
        // so the next partial update never brings back stale pixels.
        for (unsigned i = 0; i < g_damage_count; ++i)
            er_tft050_9::mirror_damage90(static_cast<const uint16_t *>(g_scanout[g_next_scanout]),
                static_cast<uint16_t *>(g_scanout[g_next_scanout ^ 1]),
                UI_H_RES, UI_V_RES, LCD_H_RES, g_damage[i]);
        if (g_animation_trace.name) g_animation_trace.mirror_us += esp_timer_get_time() - mirror_started_us;
        g_damage_count = 0;
        g_damage_full = false;
        g_next_scanout ^= 1;
        static bool first_frame = true;
        if (first_frame) {
            ESP_LOGI(TAG, "First landscape UI frame presented: 854x480 -> 480x854 RGB565");
            first_frame = false;
        }
#endif
        if (g_animation_trace.name) {
            auto &trace = g_animation_trace;
            const int64_t now = esp_timer_get_time();
#if !CONFIG_LEAF_DISPLAY_ER_TFT050_9
            trace.wait_us += now - wait_started_us;
#endif
            if (trace.previous_present_us)
                trace.max_gap_us = std::max(trace.max_gap_us, now - trace.previous_present_us);
            else
                trace.first_present_us = now - trace.started_us;
            trace.previous_present_us = now;
            ++trace.frames;
            if (trace.finish_requested) trace.finish_presented = true;
        }
    }
    lv_display_flush_ready(disp);
}

void keyboard_read_cb(lv_indev_t *, lv_indev_data_t *data) {
    keyboard_input::read_lvgl(data);
}

bool documents_partition_is_blank(const esp_partition_t *partition) {
    uint8_t block[4096];
    for (size_t offset = 0; offset < partition->size; offset += sizeof(block)) {
        size_t count = std::min(sizeof(block), static_cast<size_t>(partition->size) - offset);
        if (esp_partition_read(partition, offset, block, count) != ESP_OK) return false;
        for (size_t i = 0; i < count; ++i) {
            if (block[i] != 0xff) return false;
        }
    }
    return true;
}

bool init_documents_storage() {
    const esp_partition_t *partition = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, "documents");
    if (!partition) {
        ESP_LOGE(TAG, "Documents partition not found");
        return false;
    }
    esp_vfs_fat_mount_config_t config = VFS_FAT_MOUNT_DEFAULT_CONFIG();
    config.max_files = 12;
    config.format_if_mount_failed = documents_partition_is_blank(partition);
    esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl("/spiffs", "documents", &config, &g_documents_wl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Documents FAT mount failed (not formatting existing data): %s", esp_err_to_name(err));
        return false;
    }
    return true;
}

}  // namespace

bool init(int32_t width, int32_t height) {
    setenv("TZ", kLocalTimezone, 1);
    tzset();
    timeval startup_time {};
    startup_time.tv_sec = kBaseStartupTime;
    if (settimeofday(&startup_time, nullptr) != 0) {
        ESP_LOGE(TAG, "Failed to initialize prototype clock");
        return false;
    }
    ESP_LOGI(TAG, "Prototype clock starts at %lld (Unix seconds)",
             static_cast<long long>(kBaseStartupTime));

    if (width != UI_H_RES || height != UI_V_RES) {
        ESP_LOGW(TAG, "Ignoring requested size %ldx%ld, using %dx%d", (long)width, (long)height, UI_H_RES, UI_V_RES);
    }

#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    ESP_ERROR_CHECK(er_tft050_9::init_controller());
#endif
    if (!init_documents_storage()) {
        return false;
    }

#if !CONFIG_LEAF_DISPLAY_ER_TFT050_9
    ESP_ERROR_CHECK(gpio_set_direction((gpio_num_t)LCD_BKLT_GPIO, GPIO_MODE_OUTPUT));
    ESP_ERROR_CHECK(gpio_set_level((gpio_num_t)LCD_BKLT_GPIO, 0));

#if CONFIG_LEAF_DISPLAY_5_INCH
    // ESP32-8048S050 RGB565 signals, ordered blue, green, red.
    const int rgb_pins[16] = {
        8, 3, 46, 9, 1,
        5, 6, 7, 15, 16, 4,
        45, 48, 47, 21, 14
    };
#else
    const int rgb_pins[16] = {
        15, 7, 6, 5, 4,
        9, 46, 3, 8, 16, 1,
        14, 21, 47, 48, 45
    };
#endif

    esp_lcd_rgb_timing_t timings = {};
    timings.h_res = LCD_H_RES;
    timings.v_res = LCD_V_RES;
#if CONFIG_LEAF_DISPLAY_5_INCH
    constexpr const char *timing_preset = "ESP32-8048S050";
    timings.pclk_hz = 14000000;
    timings.hsync_pulse_width = 4;
    timings.hsync_back_porch = 8;
    timings.hsync_front_porch = 8;
    timings.vsync_pulse_width = 4;
    timings.vsync_back_porch = 8;
    timings.vsync_front_porch = 8;
#elif CONFIG_LEAF_LCD_TIMING_COMPARISON
    constexpr const char *timing_preset = "comparison";
    // Controlled comparison with LovyanGFX's ESP32-8048S070 board preset:
    // https://github.com/lovyan03/LovyanGFX/blob/master/src/lgfx_user/LGFX_Sunton_ESP32-8048S070.h
    timings.pclk_hz = 14000000;
    timings.hsync_pulse_width = 4;
    timings.hsync_back_porch = 16;
    timings.hsync_front_porch = 80;
    timings.vsync_pulse_width = 4;
    timings.vsync_back_porch = 4;
    timings.vsync_front_porch = 22;
    timings.flags.pclk_idle_high = 1;
#else
    constexpr const char *timing_preset = "baseline";
    timings.pclk_hz = 16000000;
    timings.hsync_pulse_width = 30;
    timings.hsync_back_porch = 16;
    timings.hsync_front_porch = 210;
    timings.vsync_pulse_width = 13;
    timings.vsync_back_porch = 10;
    timings.vsync_front_porch = 22;
#endif
    timings.flags.pclk_active_neg = 1;
    const uint32_t total_pixels =
        (LCD_H_RES + timings.hsync_pulse_width + timings.hsync_back_porch + timings.hsync_front_porch) *
        (LCD_V_RES + timings.vsync_pulse_width + timings.vsync_back_porch + timings.vsync_front_porch);
    ESP_LOGI(TAG, "LCD timing %s: requested PCLK %lu Hz, nominal refresh %.2f Hz, clock idle %s",
             timing_preset,
             static_cast<unsigned long>(timings.pclk_hz),
             static_cast<double>(timings.pclk_hz) / total_pixels,
             timings.flags.pclk_idle_high ? "high" : "low");

    esp_lcd_rgb_panel_config_t panel_config = {};
    panel_config.clk_src = LCD_CLK_SRC_DEFAULT;
    panel_config.timings = timings;
    panel_config.data_width = 16;
    panel_config.bits_per_pixel = 16;
    panel_config.num_fbs = 2;
    // Twelve lines retain a refill margin while leaving 25.6 KiB more internal
    // DMA memory for Wi-Fi alongside BLE. This must divide the frame height.
    panel_config.bounce_buffer_size_px = LCD_H_RES * 12;
    panel_config.dma_burst_size = 64;
    panel_config.hsync_gpio_num = (gpio_num_t)39;
#if CONFIG_LEAF_DISPLAY_5_INCH
    panel_config.vsync_gpio_num = (gpio_num_t)41;
    panel_config.de_gpio_num = (gpio_num_t)40;
#else
    panel_config.vsync_gpio_num = (gpio_num_t)40;
    panel_config.de_gpio_num = (gpio_num_t)41;
#endif
    panel_config.pclk_gpio_num = (gpio_num_t)42;
    panel_config.disp_gpio_num = GPIO_NUM_NC;
    for (int i = 0; i < 16; i++) {
        panel_config.data_gpio_nums[i] = (gpio_num_t)rgb_pins[i];
    }
    panel_config.flags.fb_in_psram = 1;
    panel_config.flags.double_fb = 1;
#else
    esp_lcd_rgb_panel_config_t panel_config = {};
    er_tft050_9::configure_rgb(panel_config);
#endif

    // The LCD ISR must keep refilling bounce buffers during document flash writes.
    // Keep its semaphore in internal RAM, accessible throughout those operations.
    g_frame_complete = xSemaphoreCreateBinaryStatic(&g_frame_complete_storage);
    if (!g_frame_complete) {
        ESP_LOGE(TAG, "LCD frame semaphore allocation failed");
        return false;
    }
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&panel_config, &g_panel));
    esp_lcd_rgb_panel_event_callbacks_t callbacks = {};
    callbacks.on_frame_buf_complete = frame_complete_cb;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(g_panel, &callbacks, nullptr));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(g_panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(g_panel));

    g_display = lv_display_create(UI_H_RES, UI_V_RES);
    if (!g_display) {
        ESP_LOGE(TAG, "lv_display_create failed");
        return false;
    }

    // The driver starts scanning framebuffer 0. Let LVGL render first into
    // framebuffer 1, then alternate after each completed presentation.
    void *front = nullptr;
    void *back = nullptr;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(g_panel, 2, &front, &back));
    const uint32_t frame_bytes = LCD_H_RES * LCD_V_RES * 2;
    std::memset(front, 0, frame_bytes);
    std::memset(back, 0, frame_bytes);
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    g_scanout[0] = front;
    g_scanout[1] = back;
    g_next_scanout = 1;
    const uint32_t logical_bytes = lv_draw_buf_width_to_stride(UI_H_RES, LV_COLOR_FORMAT_RGB565) * UI_V_RES;
    g_landscape_buffer = heap_caps_aligned_alloc(64, logical_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!g_landscape_buffer) {
        ESP_LOGE(TAG, "Landscape render buffer allocation failed (%lu bytes)", (unsigned long)logical_bytes);
        return false;
    }
    std::memset(g_landscape_buffer, 0, logical_bytes);
    lv_display_set_buffers(g_display, g_landscape_buffer, nullptr, logical_bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
    const int64_t rotation_started_us = esp_timer_get_time();
    er_tft050_9::rotate_damage90(static_cast<const uint16_t *>(g_landscape_buffer),
        static_cast<uint16_t *>(back), UI_H_RES, UI_V_RES,
        lv_draw_buf_width_to_stride(UI_H_RES, LV_COLOR_FORMAT_RGB565) / 2,
        LCD_H_RES, {0, 0, UI_H_RES - 1, UI_V_RES - 1});
    ESP_LOGI(TAG, "ER full-frame tiled rotation benchmark: %.2f ms (pixel-exact, no scaling)",
             (esp_timer_get_time() - rotation_started_us) / 1000.0);
    ESP_LOGI(TAG, "ER-TFT050-9 landscape %dx%d -> native %dx%d, 90-degree rotation; PSRAM free=%u",
             UI_H_RES, UI_V_RES, LCD_H_RES, LCD_V_RES, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
#else
    lv_display_set_buffers(g_display, back, front, frame_bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
#endif
    lv_display_set_flush_cb(g_display, lvgl_flush_cb);
    lv_display_add_event_cb(g_display, animation_refresh_event, LV_EVENT_REFR_START, nullptr);
    lv_display_add_event_cb(g_display, animation_refresh_event, LV_EVENT_RENDER_START, nullptr);
    lv_display_add_event_cb(g_display, animation_refresh_event, LV_EVENT_REFR_READY, nullptr);
    lv_display_set_default(g_display);

    g_keyboard = lv_indev_create();
    if (g_keyboard) {
        lv_indev_set_type(g_keyboard, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(g_keyboard, keyboard_read_cb);
        configure_keyboard_repeat(g_keyboard);
    }

    const esp_timer_create_args_t tick_args = {
        .callback = &lvgl_tick_cb,
        .arg = nullptr,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "lv_tick",
        .skip_unhandled_events = true,
    };
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &g_tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(g_tick_timer, 2000));

    backlight::init(LCD_BKLT_GPIO);
    return true;
}

void shutdown() {
    backlight::shutdown();
    if (g_tick_timer) {
        esp_timer_stop(g_tick_timer);
        esp_timer_delete(g_tick_timer);
        g_tick_timer = nullptr;
    }

    g_keyboard = nullptr;
    g_display = nullptr;
    g_clipboard.clear();
}

lv_display_t *get_display() {
    return g_display;
}

lv_indev_t *get_keyboard_indev() {
    return g_keyboard;
}

bool poll_event(PlatformEvent &event, uint32_t timeout_ms) {
    event = {};
    g_last_event = {};
    if (!keyboard_input::poll(event, timeout_ms)) return false;
    g_last_event = event;
    return true;
}

void requeue_last_event() {
    // Deliver each edge before a following release can replace it. Waiting for
    // the periodic input timer adds latency and can miss short key presses.
    if (g_keyboard && keyboard_input::release_lvgl_before(g_last_event)) lv_indev_read(g_keyboard);
    if (keyboard_input::forward_to_lvgl(g_last_event) && g_keyboard) {
        lv_indev_read(g_keyboard);
    }
}

void pump_events() {
    backlight::service(!g_animation_trace.name);
}

void begin_ui_animation(const char *name) {
    g_animation_trace.finish_presented = true;
    end_ui_animation(); // A reversal starts a separate sample.
    g_animation_trace = {};
    g_animation_trace.name = name;
    g_animation_trace.started_us = esp_timer_get_time();
}

void finish_ui_animation() {
    g_animation_trace.finish_requested = true;
}

void end_ui_animation() {
    if (!g_animation_trace.name) return;
    const auto trace = g_animation_trace;
    if (!trace.finish_presented && esp_timer_get_time() - trace.started_us < 1000000) return;
    g_animation_trace.name = nullptr;
    const double frames = std::max<uint32_t>(trace.frames, 1);
#if CONFIG_LEAF_DISPLAY_ER_TFT050_9
    ESP_LOGI("ui_animation", "ER rotation/frame %.1f ms; mirror/frame %.1f ms",
             trace.rotate_us / frames / 1000.0, trace.mirror_us / frames / 1000.0);
#endif
    ESP_LOGI("ui_animation", "%s: %lu presentations, elapsed %.1f ms, first %.1f ms, "
             "work/frame %.1f ms (layout/copy %.1f), LCD wait/frame %.1f ms, max gap %.1f ms",
             trace.name, static_cast<unsigned long>(trace.frames),
             (esp_timer_get_time() - trace.started_us) / 1000.0,
             trace.first_present_us / 1000.0, trace.refresh_us / frames / 1000.0,
             trace.layout_us / frames / 1000.0,
             trace.wait_us / frames / 1000.0, trace.max_gap_us / 1000.0);
}

KeyModifiers get_key_modifiers() {
    return keyboard_input::modifiers();
}

bool is_key_pressed(KeyCode key) {
    return keyboard_input::pressed(key);
}

bool was_key_pressed(KeyCode key) {
    return g_last_event.type == PlatformEvent::Type::KeyDown &&
           g_last_event.key == key && !g_last_event.repeat;
}

bool clipboard_set(const char *text) {
    g_clipboard = text ? text : "";
    return true;
}

char *clipboard_get() {
    char *text = static_cast<char *>(std::malloc(g_clipboard.size() + 1));
    if (!text) {
        return nullptr;
    }
    std::memcpy(text, g_clipboard.c_str(), g_clipboard.size() + 1);
    return text;
}

void clipboard_free(char *text) {
    std::free(text);
}

uint32_t get_ticks_ms() {
    return lv_tick_get();
}

}  // namespace platform

