#pragma once

// Installed breakout-to-breakout wiring supplied by the user, traced through
// Waveshare SKU 27686 J2. Board net names do not constrain the assigned function.
#define LCD_WIDTH 480
#define LCD_HEIGHT 854
#define LCD_DATA_GPIO_NUMS {21, 14, 13, 12, 11, 8, 39, 38, 16, 5, 45, 48, 47, 10, 9, 1}
#define LCD_PCLK_GPIO 3
#define LCD_HSYNC_GPIO 18
#define LCD_VSYNC_GPIO 17
#define LCD_DE_GPIO 40
#define LCD_SPI_SDA_GPIO 2
#define LCD_SPI_SCL_GPIO 42
#define LCD_SPI_CS_GPIO 41
#define BOARD_I2C_SDA_GPIO 15
#define BOARD_I2C_SCL_GPIO 7
#define BOARD_BL_PWM_GPIO 6
#define BOARD_EXPANDER_ADDR 0x20 // TCA9554, A2:A0 grounded
#define BOARD_BL_MASK (1u << 1) // EXIO2 = P1, active high enable
#define BOARD_RESET_MASK (1u << 2) // EXIO3 = P2, active low reset

// Experimental external timings; the panel vendor supplies no external timing table.
// See README: these are controller-derived starting values, not panel guarantees.
#define LCD_PCLK_HZ 12000000
// ST7701S v1.4 section 8.6.2, p74: minimum HSYNC 2 clocks, VSYNC 2 lines.
#define LCD_HSYNC_PULSE 2
#define LCD_HBP 16
#define LCD_HFP 16
#define LCD_VSYNC_PULSE 2
#define LCD_VBP 17
#define LCD_VFP 2
#define LCD_BOUNCE_ROWS 7 // Must divide 854 in ESP-IDF 5.5 RGB driver.
#define PATTERN_PERIOD_MS 4000
