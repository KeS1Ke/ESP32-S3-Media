#include "board_internal.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "box3_board";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t aw;
static i2c_master_dev_handle_t touch;
static i2c_master_dev_handle_t accel;
static SemaphoreHandle_t i2c_mutex;

void board_i2c_lock(void)
{
    if (i2c_mutex) xSemaphoreTake(i2c_mutex, portMAX_DELAY);
}

void board_i2c_unlock(void)
{
    if (i2c_mutex) xSemaphoreGive(i2c_mutex);
}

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

/* One read-modify-write step; callers decide how many attempts to make. The read
   and the write are one sequence: a transfer from another task must not land in
   between them. */
static esp_err_t aw_update_mask(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    uint8_t current = 0;
    board_i2c_lock();
    esp_err_t err = aw_read(reg, &current);
    if (err == ESP_OK) {
        const uint8_t updated = (uint8_t)((current | set_bits) & (uint8_t)~clear_bits);
        err = aw_write(reg, updated);
        if (err == ESP_OK) ESP_LOGI(TAG, "AW9523 reg 0x%02x: 0x%02x -> 0x%02x", reg, current, updated);
    }
    board_i2c_unlock();
    return err;
}

esp_err_t board_lcd_backlight(bool enabled)
{
    if (!aw) return ESP_ERR_INVALID_STATE;
    return aw_update_mask(0x03, enabled ? 0 : 1U, enabled ? 1U : 0);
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
        if (bus) i2c_master_bus_reset(bus);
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
    uint8_t v[sizeof(regs)] = {0};
    bool ok = true;
    board_i2c_lock();
    for (size_t i = 0; i < sizeof(regs); ++i) {
        if (aw_read(regs[i], &v[i]) != ESP_OK) ok = false;
    }
    board_i2c_unlock();
    if (!ok) {
        ESP_LOGW(TAG, "AW9523 state dump incomplete");
        return;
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
    /* Idempotent: everything that shares I2C0 takes this lock. */
    if (!i2c_mutex) i2c_mutex = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(i2c_mutex ? ESP_OK : ESP_ERR_NO_MEM);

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
