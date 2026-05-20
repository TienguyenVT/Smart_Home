#pragma once

// ============================================
// CẤU HÌNH PHẦN CỨNG - MÀN HÌNH OLED SSD1306
// ============================================

// Chân I2C (bus I2C_NUM_0)
#define SSD1306_SDA_PIN         21
#define SSD1306_SCL_PIN         22
#define SSD1306_I2C_PORT        0
#define SSD1306_I2C_SPEED       400000

// Địa chỉ I2C
#define SSD1306_I2C_ADDRESS     0x3C

// Chan RESET cho SSD1306 (neu co)
#define SSD1306_RESET_PIN       GPIO_NUM_19
#define SSD1306_RESET_DELAY_MS  100
