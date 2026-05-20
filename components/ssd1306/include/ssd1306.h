#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "driver/i2c_master.h"
#include "ssd1306_config.h"

typedef struct {
    i2c_master_dev_handle_t dev_handle;
    uint8_t address;
} ssd1306_t;

void ssd1306_init(ssd1306_t *dev);
void ssd1306_deinit(ssd1306_t *dev);
void ssd1306_clear(ssd1306_t *dev);
void ssd1306_draw_string(ssd1306_t *dev, uint8_t x, uint8_t page, const char *str);
void ssd1306_draw_bitmap(ssd1306_t *dev, uint8_t x, uint8_t y, const uint8_t *bitmap, uint8_t w, uint8_t h);
void ssd1306_display_on(ssd1306_t *dev);
void ssd1306_display_off(ssd1306_t *dev);

typedef struct {
    i2c_master_bus_handle_t bus_handle;
    i2c_master_dev_handle_t dev_handle;
    uint8_t address;
    bool running;
} ssd1306_display_t;

esp_err_t ssd1306_display_init(ssd1306_display_t *disp);
void ssd1306_display_task(void *pvParameters);

#define SSD1306_DISPLAY_TASK_NAME   "ssd1306_display"
#define SSD1306_DISPLAY_TASK_STACK  4096
#define SSD1306_DISPLAY_TASK_PRIO   3
#define SSD1306_REFRESH_INTERVAL_MS 2000
