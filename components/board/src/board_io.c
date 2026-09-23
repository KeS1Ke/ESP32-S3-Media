#include "board_internal.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "box3_board";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t aw;
static i2c_master_dev_handle_t touch;
static i2c_master_dev_handle_t accel;

static esp_err_t aw_read(uint8_t reg, uint8_t *value)
{
    ESP_RETURN_ON_ERROR(i2c_master_transmit(aw, &reg, 1, 100), TAG, "AW9523 register select");
    return i2c_master_receive(aw, value, 1, 100);
}

static esp_err_t aw_write(uint8_t reg, uint8_t value)
{
    uint8_t packet[2] = {reg, value};
    return i2c_master_transmit(aw, packet, sizeof(packet), 100);
}

static void aw_update_mask(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    uint8_t current = 0;
    ESP_ERROR_CHECK(aw_read(reg, &current));
    uint8_t updated = (uint8_t)((current | set_bits) & (uint8_t)~clear_bits);
    ESP_ERROR_CHECK(aw_write(reg, updated));
    ESP_LOGI(TAG, "AW9523 reg 0x%02x: 0x%02x -> 0x%02x", reg, current, updated);
}

i2c_master_bus_handle_t board_i2c_bus(void) { return bus; }
i2c_master_dev_handle_t board_aw9523(void) { return aw; }
i2c_master_dev_handle_t board_touch_device(void) { return touch; }
i2c_master_dev_handle_t board_accel_device(void) { return accel; }

void board_io_init(void)
{
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags.enable_internal_pullup = true,
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus));
    const i2c_device_config_t aw_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_AW9523_ADDR,
        .scl_speed_hz = 400000,
    };
    const i2c_device_config_t touch_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_TOUCH_ADDR,
        .scl_speed_hz = 400000,
    };
    const i2c_device_config_t accel_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_ACCEL_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &aw_config, &aw));
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &touch_config, &touch));
    accel = NULL;
    if (i2c_master_bus_add_device(bus, &accel_config, &accel) != ESP_OK) accel = NULL;

    /* P1_7 touch reset, P1_0 backlight, P1_5/P1_4 codec power. P0_5 amp is separate. */
    aw_update_mask(0x13, (1U << 7) | (1U << 5) | (1U << 4) | 1U, 0);
    aw_update_mask(0x05, 0, (1U << 7) | (1U << 5) | (1U << 4) | 1U);
    aw_update_mask(0x03, (1U << 7) | (1U << 5) | (1U << 4), 1U);
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "AW9523 configured; CHSC5432 reset released and LCD backlight enabled");
    board_io_accel_boot();
}
