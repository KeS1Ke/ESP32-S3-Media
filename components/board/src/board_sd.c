#include "board.h"
#include "board_internal.h"

#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

static sdmmc_card_t *card;

esp_err_t board_sd_mount(void)
{
    if (card) return ESP_OK;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = BOARD_LCD_HOST;
    /* This board/card combination fails the CSD read at 40 MHz. */
    host.max_freq_khz = 20000;
    sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot.gpio_cs = BOARD_SD_CS;
    slot.host_id = BOARD_LCD_HOST;
    const esp_vfs_fat_mount_config_t config = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };
    sdmmc_card_t *mounted = NULL;
    esp_err_t err = esp_vfs_fat_sdspi_mount("/sdcard", &host, &slot, &config, &mounted);
    if (err == ESP_OK) {
        card = mounted;
    } else {
        /* The failed mount removes the SPI device. Keep SD deselected while
           the screen uses the bus and until the media task retries. */
        ESP_ERROR_CHECK(gpio_set_level(BOARD_SD_CS, 1));
        ESP_ERROR_CHECK(gpio_set_direction(BOARD_SD_CS, GPIO_MODE_OUTPUT));
    }
    return err;
}
