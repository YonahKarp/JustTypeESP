#pragma once
#include <cstdint>

namespace er_tft050_9 {
// GPIO6 drives the filtered AP3032 feedback bias: lower HIGH duty is brighter.
// Limit maximum brightness to the tested 50% HIGH endpoint (~25 mA measured).
// UI 10..100% maps to HIGH duty 95..50%; it is not a calibrated current scale.
constexpr uint32_t backlight_high_duty(int percent, uint32_t full_duty) {
    return full_duty - (static_cast<uint32_t>(percent) * full_duty + 100) / 200;
}
}
