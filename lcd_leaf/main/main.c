#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_check.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_memory_utils.h"
#include "esp_psram.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "leaf_config.h"

static const char *TAG = "leaf_lcd";
static const int data_pins[16] = LCD_DATA_GPIO_NUMS;
_Static_assert(LCD_HEIGHT % LCD_BOUNCE_ROWS == 0, "Bounce rows must divide panel height");
_Static_assert(sizeof(data_pins) / sizeof(data_pins[0]) == 16, "RGB565 requires 16 lanes");
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t expander;
static esp_lcd_panel_handle_t panel;
static uint16_t *framebuffer;
static uint32_t vsync_count;
static bool ready, failed, cycling, backlight_on, backlight_pwm_configured;
static int pattern;

typedef struct {
    uint8_t command, count;
    uint16_t delay_ms;
    uint8_t data[16];
} init_cmd_t;
#include "panel_init.inc"

static void delay_ms(unsigned ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static esp_err_t reg_read(uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(expander, &reg, 1, value, 1, 100);
}

static esp_err_t reg_write(uint8_t reg, uint8_t value)
{
    uint8_t bytes[] = {reg, value};
    ESP_RETURN_ON_ERROR(i2c_master_transmit(expander, bytes, sizeof(bytes), 100), TAG,
                        "TCA9554 register 0x%02x write", reg);
    uint8_t actual;
    ESP_RETURN_ON_ERROR(reg_read(reg, &actual), TAG, "TCA9554 readback");
    ESP_RETURN_ON_FALSE(actual == value, ESP_FAIL, TAG,
                        "TCA9554 reg 0x%02x expected %02x read %02x", reg, value, actual);
    return ESP_OK;
}

static esp_err_t reset_level(bool high)
{
    uint8_t value;
    ESP_RETURN_ON_ERROR(reg_read(1, &value), TAG, "Read output latch");
    value &= ~(BOARD_BL_MASK | BOARD_RESET_MASK);
    if (high) value |= BOARD_RESET_MASK;
    backlight_on = false;
    return reg_write(1, value); // Reset operations always inhibit the backlight.
}

static esp_err_t backlight_set(bool on)
{
    uint8_t value;
    ESP_RETURN_ON_ERROR(reg_read(1, &value), TAG, "Read backlight latch");
    if (on) {
        // GPIO6 feeds the filtered AP3032 feedback bias. 50% high at 20 kHz
        // selects a moderate current between the HIGH/LOW DC endpoints.
        if (!backlight_pwm_configured) {
            ledc_timer_config_t timer = {
                .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                .timer_num = LEDC_TIMER_0, .freq_hz = 20000, .clk_cfg = LEDC_AUTO_CLK,
            };
            ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "Backlight PWM timer");
            ledc_channel_config_t channel = {
                .gpio_num = BOARD_BL_PWM_GPIO, .speed_mode = LEDC_LOW_SPEED_MODE,
                .channel = LEDC_CHANNEL_0, .timer_sel = LEDC_TIMER_0,
                .intr_type = LEDC_INTR_DISABLE, .duty = 128, .hpoint = 0,
            };
            ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "Backlight PWM channel");
            backlight_pwm_configured = true;
        } else {
            ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 128), TAG, "Backlight PWM duty");
            ESP_RETURN_ON_ERROR(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0), TAG, "Resume backlight PWM");
        }
        delay_ms(10); // Let the feedback bias settle before enabling the converter.
        value |= BOARD_BL_MASK;
    } else value &= ~BOARD_BL_MASK;
    ESP_RETURN_ON_ERROR(reg_write(1, value), TAG, "Backlight enable latch");
    backlight_on = on;
    if (!on && backlight_pwm_configured)
        ESP_RETURN_ON_ERROR(ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1), TAG, "Stop backlight PWM");
    ESP_LOGI(TAG, "Backlight commanded %s: EXIO2/P1=%d, GPIO6=%s; current/voltage not measured by firmware",
             on ? "ON" : "OFF", on, on ? "20kHz 50pct HIGH (moderate bias)" : "HIGH (disabled)");
    return ESP_OK;
}

static esp_err_t board_safe_init(void)
{
    // Lower-current feedback bias; EXIO2 remains the actual enable/inhibit.
    ESP_RETURN_ON_ERROR(gpio_set_level(BOARD_BL_PWM_GPIO, 1), TAG, "BL low-current bias");
    ESP_RETURN_ON_ERROR(gpio_set_direction(BOARD_BL_PWM_GPIO, GPIO_MODE_OUTPUT), TAG, "BL PWM output");
    i2c_master_bus_config_t bc = {
        .i2c_port = I2C_NUM_0, .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO, .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7, .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bc, &bus), TAG, "I2C bus creation");
    ESP_RETURN_ON_ERROR(i2c_master_probe(bus, BOARD_EXPANDER_ADDR, 100), TAG,
                        "TCA9554 missing at 0x20; do not guess another expander/address");
    i2c_device_config_t dc = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_EXPANDER_ADDR, .scl_speed_hz = 100000};
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dc, &expander), TAG, "Add TCA9554");
    uint8_t output, direction, polarity, input;
    ESP_RETURN_ON_ERROR(reg_read(1, &output), TAG, "Read initial output");
    ESP_RETURN_ON_ERROR(reg_read(3, &direction), TAG, "Read initial direction");
    ESP_RETURN_ON_ERROR(reg_read(2, &polarity), TAG, "Read polarity");
    ESP_RETURN_ON_ERROR(reg_read(0, &input), TAG, "Read inputs");
    ESP_LOGI(TAG, "TCA9554 @0x20: input=%02x latch=%02x polarity=%02x direction=%02x",
             input, output, polarity, direction);
    // Load low latch BEFORE switching P1/P2 to outputs; preserve unrelated pins.
    ESP_RETURN_ON_ERROR(reg_write(1, output & ~(BOARD_BL_MASK | BOARD_RESET_MASK)), TAG, "Safe latch");
    ESP_RETURN_ON_ERROR(reg_write(3, direction & ~(BOARD_BL_MASK | BOARD_RESET_MASK)), TAG, "Safe direction");
    ESP_LOGI(TAG, "EXIO2/P1 BL_EN LOW; GPIO6 HIGH (lower-current bias); EXIO3/P2 RESET LOW (asserted)");
    return ESP_OK;
}

// Same 9-bit, MSB-first, rising-edge write framing as EastRising's source.
// One CS pulse per command/parameter byte. Conservative ~100 kHz upper bound.
static esp_err_t spi_word(bool data, uint8_t value)
{
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_SCL_GPIO, 0), TAG, "SPI clock low");
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_CS_GPIO, 0), TAG, "SPI select");
    esp_rom_delay_us(5);
    unsigned word = ((unsigned)data << 8) | value;
    for (int bit = 8; bit >= 0; --bit) {
        ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_SCL_GPIO, 0), TAG, "SPI clock");
        ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_SDA_GPIO, (word >> bit) & 1), TAG, "SPI data");
        esp_rom_delay_us(5);
        ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_SCL_GPIO, 1), TAG, "SPI clock");
        esp_rom_delay_us(5);
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_CS_GPIO, 1), TAG, "SPI deselect");
    esp_rom_delay_us(5);
    return ESP_OK;
}

static esp_err_t controller_init(void)
{
    ESP_LOGI(TAG, "SPI SDA=%d SCL=%d CS=%d; 9-bit rising-edge writes, no readback",
             LCD_SPI_SDA_GPIO, LCD_SPI_SCL_GPIO, LCD_SPI_CS_GPIO);
    ESP_RETURN_ON_ERROR(gpio_set_level(LCD_SPI_CS_GPIO, 1), TAG, "CS inactive");
    const gpio_config_t gc = {
        .pin_bit_mask = (1ULL << LCD_SPI_SDA_GPIO) | (1ULL << LCD_SPI_SCL_GPIO) |
                        (1ULL << LCD_SPI_CS_GPIO), .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&gc), TAG, "SPI GPIO setup");
    ESP_RETURN_ON_ERROR(reset_level(true), TAG, "Reset high");
    delay_ms(10);
    ESP_RETURN_ON_ERROR(reset_level(false), TAG, "Reset assert");
    delay_ms(100);
    ESP_RETURN_ON_ERROR(reset_level(true), TAG, "Reset release");
    delay_ms(120); // Longer than vendor's 10 ms; ST7701S section 7.5.5.
    for (size_t i = 0; i < sizeof(panel_init) / sizeof(panel_init[0]); ++i) {
        const init_cmd_t *c = &panel_init[i];
        ESP_LOGI(TAG, "ST7701S init %u/%u cmd=0x%02x parameters=%u delay=%u ms",
                 (unsigned)i + 1, (unsigned)(sizeof(panel_init) / sizeof(panel_init[0])),
                 c->command, c->count, c->delay_ms);
        ESP_LOG_BUFFER_HEX_LEVEL(TAG, c->data, c->count, ESP_LOG_INFO);
        ESP_RETURN_ON_ERROR(spi_word(false, c->command), TAG, "Command send");
        for (unsigned j = 0; j < c->count; ++j)
            ESP_RETURN_ON_ERROR(spi_word(true, c->data[j]), TAG, "Parameter send");
        if (c->delay_ms) delay_ms(c->delay_ms);
    }
    ESP_LOGI(TAG, "COLMOD=0x50 (VIPF=5 native RGB565); BK0 C3=00/10/11 (DE mode)");
    return ESP_OK;
}

static bool IRAM_ATTR on_vsync(esp_lcd_panel_handle_t p,
        const esp_lcd_rgb_panel_event_data_t *e, void *ctx)
{
    (void)p; (void)e; (void)ctx;
    __atomic_fetch_add(&vsync_count, 1, __ATOMIC_RELAXED);
    return false;
}

static double nominal_hz(void)
{
    return (double)LCD_PCLK_HZ /
        ((LCD_WIDTH + LCD_HSYNC_PULSE + LCD_HBP + LCD_HFP) *
         (LCD_HEIGHT + LCD_VSYNC_PULSE + LCD_VBP + LCD_VFP));
}

static void configuration_log(void)
{
    ESP_LOGI(TAG, "RGB565 bits D0..D15: B0..4 G0..5 R0..4:");
    for (int i = 0; i < 16; ++i) ESP_LOGI(TAG, "  D%d -> GPIO%d", i, data_pins[i]);
    ESP_LOGI(TAG, "PCLK=%d HSYNC=%d VSYNC=%d DE=%d", LCD_PCLK_GPIO,
             LCD_HSYNC_GPIO, LCD_VSYNC_GPIO, LCD_DE_GPIO);
    ESP_LOGI(TAG, "%dx%d PCLK requested=%d Hz nominal refresh=%.3f Hz",
             LCD_WIDTH, LCD_HEIGHT, LCD_PCLK_HZ, nominal_hz());
    ESP_LOGI(TAG, "H pulse/BP/FP=%d/%d/%d clocks; V pulse/BP/FP=%d/%d/%d lines",
             LCD_HSYNC_PULSE, LCD_HBP, LCD_HFP, LCD_VSYNC_PULSE, LCD_VBP, LCD_VFP);
    ESP_LOGW(TAG, "External timings EXPERIMENTAL; no panel timing guarantee. Sync active LOW, DE HIGH, panel samples PCLK rising");
}

static esp_err_t rgb_init(void)
{
    ESP_RETURN_ON_FALSE(esp_psram_is_initialized(), ESP_ERR_NO_MEM, TAG, "PSRAM unavailable");
    esp_lcd_rgb_panel_config_t pc = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = LCD_PCLK_HZ, .h_res = LCD_WIDTH, .v_res = LCD_HEIGHT,
            .hsync_pulse_width = LCD_HSYNC_PULSE, .hsync_back_porch = LCD_HBP,
            .hsync_front_porch = LCD_HFP, .vsync_pulse_width = LCD_VSYNC_PULSE,
            .vsync_back_porch = LCD_VBP, .vsync_front_porch = LCD_VFP,
            .flags.pclk_active_neg = true, // ESP changes data falling, LCD samples rising.
        },
        .data_width = 16, .bits_per_pixel = 16, .num_fbs = 1,
        .bounce_buffer_size_px = LCD_WIDTH * LCD_BOUNCE_ROWS, .dma_burst_size = 64,
        .hsync_gpio_num = LCD_HSYNC_GPIO, .vsync_gpio_num = LCD_VSYNC_GPIO,
        .de_gpio_num = LCD_DE_GPIO, .pclk_gpio_num = LCD_PCLK_GPIO,
        .disp_gpio_num = -1, .flags.fb_in_psram = true,
    };
    memcpy(pc.data_gpio_nums, data_pins, sizeof(data_pins));
    ESP_LOGI(TAG, "Allocate %u-byte PSRAM framebuffer; two %u-byte DRAM bounce buffers",
             LCD_WIDTH * LCD_HEIGHT * 2, LCD_WIDTH * LCD_BOUNCE_ROWS * 2);
    ESP_RETURN_ON_ERROR(esp_lcd_new_rgb_panel(&pc, &panel), TAG, "RGB driver allocation");
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_get_frame_buffer(panel, 1, (void **)&framebuffer), TAG, "Get framebuffer");
    ESP_RETURN_ON_FALSE(esp_ptr_external_ram(framebuffer), ESP_FAIL, TAG, "Framebuffer not in PSRAM");
    memset(framebuffer, 0, LCD_WIDTH * LCD_HEIGHT * sizeof(*framebuffer));
    ESP_LOGI(TAG, "Framebuffer=%p; free PSRAM=%u bytes", framebuffer,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    const esp_lcd_rgb_panel_event_callbacks_t cb = {.on_vsync = on_vsync};
    ESP_RETURN_ON_ERROR(esp_lcd_rgb_panel_register_event_callbacks(panel, &cb, NULL), TAG, "VSYNC callback");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "RGB peripheral reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "Start RGB peripheral");
    return esp_lcd_panel_draw_bitmap(panel, 0, 0, LCD_WIDTH, LCD_HEIGHT, framebuffer);
}

// Small 5x7 font reused from lcd_stress. No LVGL or application dependencies.
static const char *glyph(char c)
{
    switch (c) {
#define G(ch, bits) case ch: return bits
    G('A',"01110100011000111111100011000110001"); G('B',"11110100011000111110100011000111110");
    G('C',"01111100001000010000100001000001111"); G('D',"11110100011000110001100011000111110");
    G('E',"11111100001000011110100001000011111"); G('F',"11111100001000011110100001000010000");
    G('G',"01111100001000010111100011000101111"); G('H',"10001100011000111111100011000110001");
    G('I',"11111001000010000100001000010011111"); G('J',"00111000100001000010100101001001100");
    G('K',"10001100101010011000101001001010001"); G('L',"10000100001000010000100001000011111");
    G('M',"10001110111010110101100011000110001"); G('N',"10001110011010110011100011000110001");
    G('O',"01110100011000110001100011000101110"); G('P',"11110100011000111110100001000010000");
    G('Q',"01110100011000110001101011001001101"); G('R',"11110100011000111110101001001010001");
    G('S',"01111100001000001110000010000111110"); G('T',"11111001000010000100001000010000100");
    G('U',"10001100011000110001100011000101110"); G('V',"10001100011000110001100010101000100");
    G('W',"10001100011000110101101011101110001"); G('X',"10001100010101000100010101000110001");
    G('Y',"10001100010101000100001000010000100"); G('Z',"11111000010001000100010001000011111");
    G('0',"01110100011001110101110011000101110"); G('1',"00100011000010000100001000010001110");
    G('2',"01110100010000100010001000100011111"); G('3',"11110000010000101110000010000111110");
    G('4',"00010001100101010010111110001000010"); G('5',"11111100001000011110000010000111110");
    G('6',"01110100001000011110100011000101110"); G('7',"11111000010001000100010000100001000");
    G('8',"01110100011000101110100011000101110"); G('9',"01110100011000101111000010000101110");
    G('.',"00000000000000000000000000011000110"); G('/',"00001000100001000100010000100010000");
    G('-',"00000000000000011111000000000000000"); G(':',"00000011000110000000011000110000000");
#undef G
    default: return "00000000000000000000000000000000000";
    }
}

static void text_line(int y, const char *s, uint16_t color)
{
    for (int x = 12; *s && x + 15 <= LCD_WIDTH; ++s, x += 18) {
        const char *g = glyph(*s);
        for (int row = 0; row < 7; ++row) for (int col = 0; col < 5; ++col)
            if (g[row * 5 + col] == '1')
                for (int dy = 0; dy < 3; ++dy) for (int dx = 0; dx < 3; ++dx)
                    if (y + row * 3 + dy < LCD_HEIGHT)
                        framebuffer[(y + row * 3 + dy) * LCD_WIDTH + x + col * 3 + dx] = color;
    }
}

static esp_err_t show_pattern(int n)
{
    static const uint16_t solids[] = {0xf800, 0x07e0, 0x001f, 0xffff, 0};
    static const uint16_t bars[] = {0xf800, 0x07e0, 0x001f, 0xffe0, 0x07ff, 0xf81f, 0xffff, 0};
    static const char *names[] = {"RED", "GREEN", "BLUE", "WHITE", "BLACK", "COLOR BARS", "CHECKERBOARD", "TEXT"};
    for (int y = 0; y < LCD_HEIGHT; ++y) for (int x = 0; x < LCD_WIDTH; ++x) {
        uint16_t c = 0;
        if (n < 5) c = solids[n];
        else if (n == 5) c = bars[x * 8 / LCD_WIDTH];
        else if (n == 6) c = ((x / 16 + y / 16) & 1) ? 0xffff : 0;
        framebuffer[y * LCD_WIDTH + x] = c;
    }
    if (n == 7) {
        char s[64];
        text_line(20, "JUSTTYPE LEAF LCD", 0xffff);
        text_line(60, "480 X 854 RGB565", 0xffff);
        snprintf(s, sizeof(s), "PCLK %.2f MHZ REQUESTED", LCD_PCLK_HZ / 1000000.0);
        text_line(100, s, 0x07e0);
        snprintf(s, sizeof(s), "REFRESH %.2f HZ NOMINAL", nominal_hz()); text_line(140, s, 0x07e0);
        snprintf(s, sizeof(s), "H %d/%d/%d PULSE/BP/FP", LCD_HSYNC_PULSE, LCD_HBP, LCD_HFP);
        text_line(180, s, 0xffff);
        snprintf(s, sizeof(s), "V %d/%d/%d PULSE/BP/FP", LCD_VSYNC_PULSE, LCD_VBP, LCD_VFP);
        text_line(220, s, 0xffff);
        text_line(280, "TIMINGS EXPERIMENTAL", 0xffe0);
        text_line(320, backlight_on ? "BOARD BACKLIGHT ON" : "BOARD BACKLIGHT OFF", 0xffe0);
        // Separate single-bit stripes make missing/stuck data lanes easier to see.
        for (int bit = 0; bit < 16; ++bit) for (int y = 400; y < 600; ++y)
            for (int x = bit * 30; x < (bit + 1) * 30; ++x)
                framebuffer[y * LCD_WIDTH + x] = 1u << bit;
        text_line(640, "D0 TO D15 LEFT TO RIGHT", 0xffff);
    }
    ESP_LOGI(TAG, "Pattern %d: %s", n + 1, names[n]);
    // One framebuffer: transitions can tear; judge the settled pattern.
    return esp_lcd_panel_draw_bitmap(panel, 0, 0, LCD_WIDTH, LCD_HEIGHT, framebuffer);
}

static void fail(const char *stage, esp_err_t err)
{
    failed = true; ready = false; cycling = false;
    ESP_LOGE(TAG, "FAILED stage=%s: %s (0x%x). No initialization success claimed.", stage, esp_err_to_name(err), err);
    if (panel) {
        esp_err_t cleanup = esp_lcd_panel_del(panel);
        ESP_LOGW(TAG, "RGB cleanup: %s", esp_err_to_name(cleanup));
        panel = NULL; framebuffer = NULL;
    }
    if (expander) {
        esp_err_t safe = reset_level(false);
        ESP_LOGW(TAG, "Assert reset / hold BL low: %s", esp_err_to_name(safe));
    }
    ESP_LOGW(TAG, "Power down and check wiring; reboot to retry. Never enable backlight here.");
}

static void help(void)
{
    puts("Commands + Enter: start = initialize installed breakout wiring; status; help");
    puts("After start: 1 red, 2 green, 3 blue, 4 white, 5 black, 6 bars, 7 checker, 8 text");
    puts("cycle = red through text every 4s; next; pause. Pattern commands pause cycling.");
    puts("Use visual commands only after controller/RGB and independent backlight checks.");
    puts("backlight on / backlight off: manual board driver control; defaults OFF at boot.");
}

static void command(const char *s)
{
    if (!strcmp(s, "help")) { help(); return; }
    if (!strcmp(s, "status")) {
        configuration_log();
        ESP_LOGI(TAG, "State=%s VSYNC count=%" PRIu32 " PSRAM free=%u; board backlight commanded %s",
                 failed ? "FAILED" : ready ? "READY" : "WAITING_FOR_START",
                 __atomic_load_n(&vsync_count, __ATOMIC_RELAXED),
                 (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), backlight_on ? "ON" : "OFF");
        return;
    }
    if (!strcmp(s, "backlight off") || !strcmp(s, "backlight on")) {
        bool on = !strcmp(s, "backlight on");
        if (!expander || (on && (!ready || failed))) {
            ESP_LOGW(TAG, "Backlight ON requires successful LCD initialization and an available expander");
            return;
        }
        esp_err_t err = backlight_set(on);
        if (err != ESP_OK) fail("Backlight control", err);
        else if (ready && pattern == 7) {
            err = show_pattern(pattern);
            if (err != ESP_OK) fail("Update backlight text", err);
        }
        return;
    }
    if (failed) { ESP_LOGE(TAG, "Failed state; reboot after checking wiring"); return; }
    if (!strcmp(s, "start")) {
        if (ready) { ESP_LOGI(TAG, "Already initialized"); return; }
        esp_err_t err = controller_init();
        if (err != ESP_OK) { fail("ST7701S write sequence", err); return; }
        err = rgb_init();
        if (err != ESP_OK) { fail("RGB startup", err); return; }
        uint32_t before = __atomic_load_n(&vsync_count, __ATOMIC_RELAXED);
        delay_ms(1000);
        uint32_t frames = __atomic_load_n(&vsync_count, __ATOMIC_RELAXED) - before;
        if (!frames) { fail("No ESP RGB VSYNC interrupts", ESP_ERR_TIMEOUT); return; }
        ready = true; pattern = 4;
        ESP_LOGI(TAG, "INITIALIZATION_COMPLETE: writes sent, framebuffer allocated, ESP RGB running (%" PRIu32 " frames/~1s)", frames);
        ESP_LOGW(TAG, "This proves software/peripheral progress, NOT panel receipt or image correctness. SPI has no readback.");
        ESP_LOGW(TAG, "Backlight driver OFF. Holding BLACK until a visual command; use backlight on only after electrical validation.");
        return;
    }
    if (!ready) { ESP_LOGW(TAG, "First check installed wiring, then issue start"); return; }
    if (!strcmp(s, "pause")) { cycling = false; return; }
    if (!strcmp(s, "cycle")) { cycling = true; pattern = 0; }
    else if (!strcmp(s, "next")) { cycling = false; pattern = (pattern + 1) % 8; }
    else if (strlen(s) == 1 && s[0] >= '1' && s[0] <= '8') { cycling = false; pattern = s[0] - '1'; }
    else { help(); return; }
    esp_err_t err = show_pattern(pattern);
    if (err != ESP_OK) fail("Draw pattern", err);
}

void app_main(void)
{
    ESP_LOGW(TAG, "Standalone ER-TFT050-9 diagnostic; backlight defaults OFF, manual enable only after electrical validation");
    esp_err_t err = board_safe_init();
    if (err != ESP_OK) fail("Board / backlight inhibit / expander", err);
    esp_chip_info_t chip; esp_chip_info(&chip);
    uint32_t flash_size = 0;
    err = esp_flash_get_size(NULL, &flash_size);
    ESP_LOGI(TAG, "IDF=%s chip model=%d rev=%d cores=%d features=0x%" PRIx32 " reset_reason=%d",
             esp_get_idf_version(), chip.model, chip.revision, chip.cores, chip.features, esp_reset_reason());
    ESP_LOGI(TAG, "Flash query=%s bytes=%" PRIu32 "; PSRAM initialized=%d bytes=%u free=%u",
             esp_err_to_name(err), flash_size, esp_psram_is_initialized(), (unsigned)esp_psram_get_size(),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    configuration_log(); help();
    // IDF 5.5.6 VFS nonblocking reads query the driver's RX ring-buffer size.
    // Install it explicitly; the default polling console otherwise never receives.
    usb_serial_jtag_driver_config_t usb_config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    err = usb_serial_jtag_driver_install(&usb_config);
    if (err != ESP_OK) { fail("USB serial driver install", err); return; }
    usb_serial_jtag_vfs_use_driver();
    usb_serial_jtag_vfs_set_rx_line_endings(ESP_LINE_ENDINGS_LF);
    if (!failed)
        ESP_LOGW(TAG, "WAITING_FOR_START: LCD held in reset, no SPI/RGB output yet. See installed wiring table in README.");
    if (fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK) < 0) {
        fail("Nonblocking serial input", ESP_FAIL); return;
    }
    char line[64]; size_t length = 0; bool overflow = false;
    int64_t last_pattern = esp_timer_get_time(), last_report = last_pattern;
    uint32_t last_vsync = 0;
    for (;;) {
        char c;
        ssize_t count = read(STDIN_FILENO, &c, 1);
        if (count == 1) {
            if (c == '\r' || c == '\n') {
                line[length] = 0;
                if (overflow) ESP_LOGW(TAG, "Command too long; discarded");
                else if (length) {
                    bool was_ready = ready;
                    command(line);
                    last_pattern = esp_timer_get_time();
                    if (!was_ready && ready) {
                        last_report = last_pattern;
                        last_vsync = __atomic_load_n(&vsync_count, __ATOMIC_RELAXED);
                    }
                }
                length = 0; overflow = false;
            } else if (c == '\b' || c == 127) { if (length) --length; }
            else if (c >= 32 && c <= 126) {
                if (length + 1 < sizeof(line)) line[length++] = c;
                else overflow = true;
            }
        } else if (count < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            ESP_LOGE(TAG, "Serial read error errno=%d", errno);
            delay_ms(1000);
        }
        int64_t now = esp_timer_get_time();
        if (ready && cycling && now - last_pattern >= PATTERN_PERIOD_MS * 1000LL) {
            pattern = (pattern + 1) % 8;
            err = show_pattern(pattern);
            if (err != ESP_OK) fail("Cycle pattern", err);
            last_pattern = now;
        }
        if (ready && now - last_report >= 5000000) {
            uint32_t current = __atomic_load_n(&vsync_count, __ATOMIC_RELAXED);
            ESP_LOGI(TAG, "ESP VSYNC measured=%.3f Hz; inferred PCLK=%.3f MHz; free PSRAM=%u; BL commanded %s",
                     (current - last_vsync) * 1000000.0 / (now - last_report),
                     (current - last_vsync) * 1.0 / (now - last_report) *
                     (LCD_WIDTH + LCD_HSYNC_PULSE + LCD_HBP + LCD_HFP) *
                     (LCD_HEIGHT + LCD_VSYNC_PULSE + LCD_VBP + LCD_VFP),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), backlight_on ? "ON" : "OFF");
            last_vsync = current; last_report = now;
        } else if (!ready) { last_report = now; last_vsync = __atomic_load_n(&vsync_count, __ATOMIC_RELAXED); }
        delay_ms(10);
    }
}
