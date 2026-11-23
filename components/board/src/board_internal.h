#pragma once

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"

#define BOARD_LCD_HOST SPI2_HOST
#define BOARD_LCD_SCLK GPIO_NUM_15
#define BOARD_LCD_MOSI GPIO_NUM_16
#define BOARD_LCD_MISO GPIO_NUM_17
#define BOARD_LCD_CS GPIO_NUM_47
#define BOARD_LCD_DC GPIO_NUM_48
#define BOARD_SD_CS GPIO_NUM_18
#define BOARD_I2C_SCL GPIO_NUM_2
#define BOARD_I2C_SDA GPIO_NUM_3
#define BOARD_AW9523_ADDR 0x59
#define BOARD_TOUCH_ADDR 0x2e
#define BOARD_ACCEL_ADDR 0x19

#ifdef __cplusplus
extern "C" {
#endif

void board_io_init(void);
void board_lcd_init(bool storage_enabled);
void board_io_accel_boot(void);
i2c_master_dev_handle_t board_touch_device(void);
i2c_master_dev_handle_t board_accel_device(void);

#ifdef __cplusplus
}
#endif
