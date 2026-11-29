#include "boards/er_tft050_9_backlight_policy.h"
#include "boards/er_tft050_9_config.h"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <set>
#include <vector>
#include <random>
#include "boards/er_tft050_9_rotation.h"

// Independent scalar reference uses the mapping implemented by LVGL 9.2.2.
static std::vector<uint16_t> reference(const std::vector<uint16_t> &src,
                                     int w, int h, int ss, int ds) {
    std::vector<uint16_t> out(w * ds + 17, 0xa55a);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
        out[(w - 1 - x) * ds + y] = src[y * ss + x];
    return out;
}
static void test_rotation(int w, int h) {
    using namespace er_tft050_9;
    const int ss = w + 3, ds = h + 5;
    std::mt19937 random(42);
    std::vector<uint16_t> src(h * ss + 17, 0xa55a);
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x)
        src[y * ss + x] = static_cast<uint16_t>(random());
    auto expected = reference(src, w, h, ss, ds);
    std::vector<uint16_t> a(expected.size(), 0xa55a), b(a);
    rotate_damage90(src.data(), a.data(), w, h, ss, ds, {0, 0, w - 1, h - 1});
    assert(a == expected); // Includes every pixel, padding and trailing canary.
    mirror_damage90(a.data(), b.data(), w, h, ds, {0, 0, w - 1, h - 1});
    assert(b == a);
    const auto untouched_source = src;
    for (int frame = 0; frame < 40; ++frame) {
        DamageRect r{int(random() % (w + 20)) - 10, int(random() % (h + 20)) - 10,
                     int(random() % (w + 20)) - 10, int(random() % (h + 20)) - 10};
        if (r.x1 > r.x2) std::swap(r.x1, r.x2);
        if (r.y1 > r.y2) std::swap(r.y1, r.y2);
        DamageRect c = r;
        if (clip_damage(c, w, h))
            for (int y = c.y1; y <= c.y2; ++y) for (int x = c.x1; x <= c.x2; ++x)
                src[y * ss + x] = static_cast<uint16_t>(random());
        rotate_damage90(src.data(), b.data(), w, h, ss, ds, r);
        expected = reference(src, w, h, ss, ds);
        assert(b == expected);
        mirror_damage90(b.data(), a.data(), w, h, ds, r);
        assert(a == expected); // Alternating scanout never reintroduces old pixels.
        a.swap(b);
    }
    for (int y = 0; y < h; ++y) for (int x = w; x < ss; ++x)
        assert(src[y * ss + x] == untouched_source[y * ss + x]);
}

int main() {
    test_rotation(3, 2);
    test_rotation(35, 19);
    test_rotation(854, 480);
    assert(LCD_HSYNC_PULSE >= 2 && LCD_VSYNC_PULSE >= 2);
    using er_tft050_9::backlight_high_duty;
    constexpr uint32_t full = 1024;
    // Increasing UI brightness must never exceed the bench-tested current endpoint.
    uint32_t previous = full;
    for (int percent = 10; percent <= 100; ++percent) {
        const uint32_t high = backlight_high_duty(percent, full);
        assert(high >= full / 2 && high <= full);
        assert(high <= previous);
        previous = high;
    }
    assert(backlight_high_duty(100, full) == 512);
    assert(backlight_high_duty(10, full) == 973);
    const int pins[] = LCD_DATA_GPIO_NUMS;
    std::set<int> used;
    for (int pin : pins) assert(used.insert(pin).second);
    for (int pin : {LCD_PCLK_GPIO, LCD_HSYNC_GPIO, LCD_VSYNC_GPIO, LCD_DE_GPIO,
                    LCD_SPI_SDA_GPIO, LCD_SPI_SCL_GPIO, LCD_SPI_CS_GPIO,
                    BOARD_I2C_SDA_GPIO, BOARD_I2C_SCL_GPIO, BOARD_BL_PWM_GPIO})
        assert(used.insert(pin).second);
    assert(LCD_HEIGHT % LCD_BOUNCE_ROWS == 0);
    assert(LCD_WIDTH * LCD_HEIGHT * 2 == 819840);
    std::cout << "ER-TFT050-9 pixel-exact dirty rotation, scanout synchronization, GPIOs, sync minima and backlight cap passed\n";
}
