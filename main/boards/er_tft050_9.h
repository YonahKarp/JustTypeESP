#pragma once
#include "esp_err.h"
#include "esp_lcd_panel_rgb.h"

namespace er_tft050_9 {
constexpr int native_width = 480;
constexpr int native_height = 854;
constexpr int width = 854;
constexpr int height = 480;
constexpr int backlight_gpio = 6;

// Configure reset/expander/backlight inhibit, then send the verified panel sequence.
esp_err_t init_controller();
esp_err_t backlight_enable(bool enable);
void configure_rgb(esp_lcd_rgb_panel_config_t &config);
}
