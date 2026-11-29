// Ported from the visually verified lcd_leaf diagnostic and EastRising initialization.
#include "er_tft050_9.h"
#include "er_tft050_9_config.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>
namespace er_tft050_9 {
namespace {
static const char *TAG = "er_tft050_9";
static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t expander;
struct init_cmd_t { uint8_t command, count; uint16_t delay_ms; uint8_t data[16]; };
#include "er_tft050_9_init.inc"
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
    return reg_write(1, value); // Reset operations always inhibit the backlight.
}


static esp_err_t board_safe_init(void)
{
    // Lower-current feedback bias; EXIO2 remains the actual enable/inhibit.
    ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(BOARD_BL_PWM_GPIO), 1), TAG, "BL low-current bias");
    ESP_RETURN_ON_ERROR(gpio_set_direction(static_cast<gpio_num_t>(BOARD_BL_PWM_GPIO), GPIO_MODE_OUTPUT), TAG, "BL PWM output");
    i2c_master_bus_config_t bc = {};
    bc.i2c_port = I2C_NUM_0;
    bc.sda_io_num = static_cast<gpio_num_t>(BOARD_I2C_SDA_GPIO);
    bc.scl_io_num = static_cast<gpio_num_t>(BOARD_I2C_SCL_GPIO);
    bc.clk_source = I2C_CLK_SRC_DEFAULT;
    bc.glitch_ignore_cnt = 7;
    bc.flags.enable_internal_pullup = true;
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bc, &bus), TAG, "I2C bus creation");
    ESP_RETURN_ON_ERROR(i2c_master_probe(bus, BOARD_EXPANDER_ADDR, 100), TAG,
                        "TCA9554 missing at 0x20; do not guess another expander/address");
    i2c_device_config_t dc = {};
    dc.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dc.device_address = BOARD_EXPANDER_ADDR;
    dc.scl_speed_hz = 100000;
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
    ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_SCL_GPIO), 0), TAG, "SPI clock low");
    ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_CS_GPIO), 0), TAG, "SPI select");
    esp_rom_delay_us(5);
    unsigned word = ((unsigned)data << 8) | value;
    for (int bit = 8; bit >= 0; --bit) {
        ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_SCL_GPIO), 0), TAG, "SPI clock");
        ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_SDA_GPIO), (word >> bit) & 1), TAG, "SPI data");
        esp_rom_delay_us(5);
        ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_SCL_GPIO), 1), TAG, "SPI clock");
        esp_rom_delay_us(5);
    }
    ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_CS_GPIO), 1), TAG, "SPI deselect");
    esp_rom_delay_us(5);
    return ESP_OK;
}

static esp_err_t controller_init(void)
{
    ESP_LOGI(TAG, "SPI SDA=%d SCL=%d CS=%d; 9-bit rising-edge writes, no readback",
             LCD_SPI_SDA_GPIO, LCD_SPI_SCL_GPIO, LCD_SPI_CS_GPIO);
    ESP_RETURN_ON_ERROR(gpio_set_level(static_cast<gpio_num_t>(LCD_SPI_CS_GPIO), 1), TAG, "CS inactive");
    gpio_config_t gc = {};
    gc.pin_bit_mask = (1ULL << LCD_SPI_SDA_GPIO) | (1ULL << LCD_SPI_SCL_GPIO) | (1ULL << LCD_SPI_CS_GPIO);
    gc.mode = GPIO_MODE_OUTPUT;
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


} // namespace
esp_err_t init_controller() {
    ESP_RETURN_ON_ERROR(board_safe_init(), TAG, "Board initialization");
    return controller_init();
}
esp_err_t backlight_enable(bool enable) {
    ESP_RETURN_ON_FALSE(expander, ESP_ERR_INVALID_STATE, TAG, "Expander not initialized");
    uint8_t value;
    ESP_RETURN_ON_ERROR(reg_read(1, &value), TAG, "Backlight output latch");
    value = enable ? (value | BOARD_BL_MASK) : (value & ~BOARD_BL_MASK);
    ESP_RETURN_ON_ERROR(reg_write(1, value), TAG, "Backlight enable");
    ESP_LOGI(TAG, "Backlight enable %s (TCA9554 latch verified)", enable ? "ON" : "OFF");
    return ESP_OK;
}
void configure_rgb(esp_lcd_rgb_panel_config_t &c) {
    const int pins[16] = LCD_DATA_GPIO_NUMS;
    c.clk_src = LCD_CLK_SRC_DEFAULT;
    c.timings.pclk_hz = LCD_PCLK_HZ;
    c.timings.h_res = native_width;
    c.timings.v_res = native_height;
    c.timings.hsync_pulse_width = LCD_HSYNC_PULSE;
    c.timings.hsync_back_porch = LCD_HBP;
    c.timings.hsync_front_porch = LCD_HFP;
    c.timings.vsync_pulse_width = LCD_VSYNC_PULSE;
    c.timings.vsync_back_porch = LCD_VBP;
    c.timings.vsync_front_porch = LCD_VFP;
    c.timings.flags.pclk_active_neg = 1;
    c.data_width = 16;
    c.bits_per_pixel = 16;
    c.num_fbs = 2;
    c.bounce_buffer_size_px = native_width * LCD_BOUNCE_ROWS;
    c.dma_burst_size = 64;
    c.hsync_gpio_num = LCD_HSYNC_GPIO;
    c.vsync_gpio_num = LCD_VSYNC_GPIO;
    c.de_gpio_num = LCD_DE_GPIO;
    c.pclk_gpio_num = LCD_PCLK_GPIO;
    c.disp_gpio_num = -1;
    std::memcpy(c.data_gpio_nums, pins, sizeof(pins));
    c.flags.fb_in_psram = 1;
    c.flags.double_fb = 1;
    ESP_LOGI(TAG, "Installed wiring: B 21/14/13/12/11, G 8/39/38/16/5/45, R 48/47/10/9/1");
    ESP_LOGI(TAG, "Native 480x854 RGB565; PCLK GPIO3 12 MHz; HS18/VS17/DE40; H %d/%d/%d V %d/%d/%d; bounce 7 lines",
             LCD_HSYNC_PULSE, LCD_HBP, LCD_HFP, LCD_VSYNC_PULSE, LCD_VBP, LCD_VFP);
}
} // namespace er_tft050_9
