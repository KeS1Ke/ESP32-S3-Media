#include "board.h"
#include "board_internal.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "box3_keys";

/* KEY_K0 = SW1 on GPIO0 (strapping, active-low, board 4.7k pull-up). After boot
   we only ever read it as an input — never drive it, or download/boot mode breaks.
   KEY_K1 / KEY_K2 sit on AW9523 P0. Schematic text (atk-schematic.txt / BOX3 p.10
   pin↔net) says P0_0 = KEY_K1, P0_1 = KEY_K2. Older notes disagree (some swap
   K1/K2 with LED nets). Prefer the schematic text here; if a board responds
   inverted, swap BOARD_KEY_AW_K1_BIT / BOARD_KEY_AW_K2_BIT and retest. */
#define BOARD_KEY_GPIO_K0 GPIO_NUM_0
#define BOARD_KEY_AW_K1_BIT (1U << 0) /* P0_0 */
#define BOARD_KEY_AW_K2_BIT (1U << 1) /* P0_1 */
#define BOARD_KEY_DEBOUNCE_US 30000   /* 30 ms stable before accepting an edge */

static bool s_ready;
static uint32_t s_stable;      /* debounced pressed mask */
static uint32_t s_raw_candidate;
static uint32_t s_release_edges; /* falling edges latched by poll */
static int64_t s_changed_us;

static esp_err_t aw_reg_read(uint8_t reg, uint8_t *value)
{
    i2c_master_dev_handle_t aw = board_aw9523();
    if (!aw) return ESP_ERR_INVALID_STATE;
    board_i2c_lock();
    esp_err_t err = i2c_master_transmit(aw, &reg, 1, 100);
    if (err == ESP_OK) err = i2c_master_receive(aw, value, 1, 100);
    board_i2c_unlock();
    return err;
}

static esp_err_t aw_reg_rmw(uint8_t reg, uint8_t set_bits, uint8_t clear_bits)
{
    i2c_master_dev_handle_t aw = board_aw9523();
    if (!aw) return ESP_ERR_INVALID_STATE;
    uint8_t current = 0;
    board_i2c_lock();
    esp_err_t err = i2c_master_transmit(aw, &reg, 1, 100);
    if (err == ESP_OK) err = i2c_master_receive(aw, &current, 1, 100);
    if (err == ESP_OK) {
        const uint8_t updated = (uint8_t)((current | set_bits) & (uint8_t)~clear_bits);
        const uint8_t packet[2] = {reg, updated};
        err = i2c_master_transmit(aw, packet, sizeof(packet), 100);
    }
    board_i2c_unlock();
    return err;
}

static uint32_t sample_raw(void)
{
    uint32_t mask = 0;
    /* Active-low: pressed when the pin reads 0. */
    if (gpio_get_level(BOARD_KEY_GPIO_K0) == 0) mask |= BOARD_KEY_MASK(BOARD_KEY_K0);

    uint8_t p0_in = 0xff;
    if (aw_reg_read(0x00, &p0_in) == ESP_OK) {
        if ((p0_in & BOARD_KEY_AW_K1_BIT) == 0) mask |= BOARD_KEY_MASK(BOARD_KEY_K1);
        if ((p0_in & BOARD_KEY_AW_K2_BIT) == 0) mask |= BOARD_KEY_MASK(BOARD_KEY_K2);
    }
    return mask;
}

void board_keys_init(void)
{
    /* Input only, pull-up kept (board already has 4.7k; internal pull-up is a
       belt-and-suspenders so a floating strap does not look pressed). */
    const gpio_config_t k0 = {
        .pin_bit_mask = 1ULL << BOARD_KEY_GPIO_K0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&k0));

    /* P0_0 / P0_1 → GPIO mode, input, interrupt off (we poll; leaving INT enabled
       would yank ESP_INT/GPIO42 every key press — see docs/器件.md b6). Hold the
       same I2C lock pattern as board_io / audio_out. Do not touch P0_5 (PA_CTRL). */
    const uint8_t key_bits = (uint8_t)(BOARD_KEY_AW_K1_BIT | BOARD_KEY_AW_K2_BIT);
    esp_err_t err = aw_reg_rmw(0x12, key_bits, 0);       /* LED mode → GPIO */
    if (err == ESP_OK) err = aw_reg_rmw(0x04, key_bits, 0); /* cfg → input */
    if (err == ESP_OK) err = aw_reg_rmw(0x06, key_bits, 0); /* INT disable */
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "AW9523 key pins not configured (%s); K1/K2 unavailable", esp_err_to_name(err));
    }

    s_stable = sample_raw();
    s_raw_candidate = s_stable;
    s_changed_us = esp_timer_get_time();
    s_ready = true;
    ESP_LOGI(TAG, "Keys ready: K0=GPIO0, K1=AW9523 P0_0, K2=AW9523 P0_1 (schematic text; see comment)");
}

uint32_t board_keys_level(void)
{
    return s_stable;
}

uint32_t board_keys_poll(void)
{
    if (!s_ready) return 0;

    const uint32_t raw = sample_raw();
    const int64_t now = esp_timer_get_time();
    if (raw != s_raw_candidate) {
        s_raw_candidate = raw;
        s_changed_us = now;
        return 0;
    }
    if ((now - s_changed_us) < BOARD_KEY_DEBOUNCE_US) return 0;

    const uint32_t prev = s_stable;
    s_stable = raw;
    /* Latch falling edges for board_keys_released(); OR so a skipped read still sees them. */
    s_release_edges |= (uint32_t)(prev & ~s_stable);
    return (uint32_t)(s_stable & ~prev); /* rising edges = newly pressed */
}

uint32_t board_keys_released(void)
{
    const uint32_t edges = s_release_edges;
    s_release_edges = 0;
    return edges;
}
