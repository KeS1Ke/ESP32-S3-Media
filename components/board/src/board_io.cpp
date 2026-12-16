#include "board_i2c_guard.hpp"
#include "board_internal.h"

#include <expected>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "s3media_board";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t aw;
static i2c_master_dev_handle_t touch;
static i2c_master_dev_handle_t accel;
static SemaphoreHandle_t i2c_mutex;

void board_i2c_lock(void)
{
    configASSERT(i2c_mutex != nullptr);
    xSemaphoreTake(i2c_mutex, portMAX_DELAY);
}

void board_i2c_unlock(void)
{
    configASSERT(i2c_mutex != nullptr);
    xSemaphoreGive(i2c_mutex);
}

[[nodiscard]] static std::expected<uint8_t, esp_err_t> aw_read(uint8_t reg)
{
    esp_err_t err = i2c_master_transmit(aw, &reg, 1, 100);
    if (err != ESP_OK) return std::unexpected(err);
    uint8_t value;
    err = i2c_master_receive(aw, &value, 1, 100);
    if (err != ESP_OK) return std::unexpected(err);
    return value;
}

static esp_err_t aw_write(uint8_t reg, uint8_t value)
{
    uint8_t packet[2] = {reg, value};
    return i2c_master_transmit(aw, packet, sizeof(packet), 100);
}

/* One read-modify-write step; callers decide how many attempts to make. The read
   and the write are one sequence: a transfer from another task must not land in
   between them. */
static esp_err_t aw_update_mask(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    BoardI2cGuard lock;
    const auto current = aw_read(reg);
    if (!current) return current.error();
    const uint8_t updated = static_cast<uint8_t>((*current | set_bits) & ~clear_bits);
    esp_err_t err = aw_write(reg, updated);
    if (err == ESP_OK) ESP_LOGI(TAG, "AW9523 reg 0x%02x: 0x%02x -> 0x%02x", reg, *current, updated);
    return err;
}

/* Cold-boot I2C glitches can NAK the first AW9523 access. Retry each read-modify-write
   with a bus clear in between; if it still fails, stop the boot: without the expander
   there is no backlight, no touch reset and no codec power, so a reset loop is the
   documented trade-off (see docs/板级.md). */
static void aw_update_mask_retry(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    esp_err_t err = aw_update_mask(reg, set_bits, clear_bits);
    for (int attempt = 2; err != ESP_OK && attempt <= 4; ++attempt) {
        ESP_LOGW(TAG, "AW9523 reg 0x%02x attempt %d/4 failed (%s)", reg, attempt - 1, esp_err_to_name(err));
        const esp_err_t reset = i2c_master_bus_reset(bus);
        if (reset != ESP_OK) ESP_LOGW(TAG, "I2C0 reset failed (%s)", esp_err_to_name(reset));
        vTaskDelay(pdMS_TO_TICKS(20));
        err = aw_update_mask(reg, set_bits, clear_bits);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "AW9523 reg 0x%02x read-modify-write failed 4 times (%s): touch reset, "
                      "backlight and codec power left unconfigured", reg, esp_err_to_name(err));
        ESP_ERROR_CHECK(err);
    }
}

/* One-line-per-port register dump for bring-up diagnosis. The expander keeps its
   registers across MCU resets (only VDD_3V3 or RSTN clears them), so the values a
   fresh boot reads tell whether the state is factory-fresh or was left behind.
   Reads have no side effects; the ID register doubles as a bus sanity check. */
static void aw_dump_state(void)
{
    static const uint8_t regs[] = {0x00, 0x02, 0x04, 0x06, 0x01, 0x03, 0x05, 0x07, 0x11, 0x12, 0x13, 0x10};
    uint8_t v[sizeof(regs)];
    {
        BoardI2cGuard lock;
        for (size_t i = 0; i < sizeof(regs); ++i) {
            const auto value = aw_read(regs[i]);
            if (!value) {
                ESP_LOGW(TAG, "AW9523 state dump incomplete at reg 0x%02x (%s)",
                         regs[i], esp_err_to_name(value.error()));
                return;
            }
            v[i] = *value;
        }
    }
    ESP_LOGI(TAG, "AW9523 P0 in=%02x out=%02x cfg=%02x int=%02x", v[0], v[1], v[2], v[3]);
    ESP_LOGI(TAG, "AW9523 P1 in=%02x out=%02x cfg=%02x int=%02x", v[4], v[5], v[6], v[7]);
    ESP_LOGI(TAG, "AW9523 misc id=%02x ctl=%02x led0=%02x led1=%02x", v[11], v[8], v[9], v[10]);
}

i2c_master_bus_handle_t board_i2c_bus(void) { return bus; }
i2c_master_dev_handle_t board_aw9523(void) { return aw; }
i2c_master_dev_handle_t board_touch_device(void) { return touch; }
i2c_master_dev_handle_t board_accel_device(void) { return accel; }

void board_io_init(void)
{
    /* Run once at boot before clients of the shared bus start. */
    i2c_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(i2c_mutex ? ESP_OK : ESP_ERR_NO_MEM);

    const i2c_master_bus_config_t bus_config = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = BOARD_I2C_SDA,
        .scl_io_num = BOARD_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .intr_priority = 0,
        .trans_queue_depth = 0,
        .flags = {.enable_internal_pullup = true, .allow_pd = false},
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus));
    const i2c_device_config_t aw_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_AW9523_ADDR,
        .scl_speed_hz = 400000,
        .scl_wait_us = 0,
        .flags = {},
    };
    const i2c_device_config_t touch_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_TOUCH_ADDR,
        .scl_speed_hz = 400000,
        .scl_wait_us = 0,
        .flags = {},
    };
    const i2c_device_config_t accel_config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BOARD_ACCEL_ADDR,
        .scl_speed_hz = 400000,
        .scl_wait_us = 0,
        .flags = {},
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &aw_config, &aw));
    ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &touch_config, &touch));
    const esp_err_t accel_error = i2c_master_bus_add_device(bus, &accel_config, &accel);
    if (accel_error != ESP_OK) {
        accel = nullptr;
        ESP_LOGW(TAG, "SC7A20H attach failed (%s)", esp_err_to_name(accel_error));
    }

    /* P1_7 touch reset, P1_0 backlight, P1_5/P1_4 codec power. P0_5 amp is separate.
       P1_6 (VDD_2V8_EN) powers the GC0308 camera (RT9193-28). It is driven high here
       and never driven low: whether dropping 2.8 V lets the sensor clamp SDA/SCL is
       untested, so the rail stays on for the whole session.
       Never drive P1_5 (VDDA_3V3_EN) low: without that rail the codec and the mic
       ADC clamp SDA/SCL through their ESD diodes and the bus goes down with them. */
    aw_update_mask_retry(0x13, (1U << 7) | (1U << 6) | (1U << 5) | (1U << 4) | 1U, 0);
    aw_update_mask_retry(0x05, 0, (1U << 7) | (1U << 6) | (1U << 5) | (1U << 4) | 1U);
    aw_update_mask_retry(0x03, (1U << 7) | (1U << 6) | (1U << 5) | (1U << 4), 1U);
    aw_dump_state();
    vTaskDelay(pdMS_TO_TICKS(10));
    ESP_LOGI(TAG, "AW9523 configured; CHSC5432 reset released and LCD backlight enabled");
    board_io_accel_boot();
}
