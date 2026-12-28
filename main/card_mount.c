#include "bsp/esp-bsp.h"
#include "card.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"

static const char *TAG = "card";

bool card_mount(void)
{
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = BSP_SD_CLK, slot.cmd = BSP_SD_CMD, slot.d0 = BSP_SD_D0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_sdmmc_mount_config_t config = {.format_if_mount_failed = false, .max_files = 11};
    sdmmc_card_t *card;
    esp_log_level_set("sdmmc_common", ESP_LOG_NONE); // the slot may be empty
    esp_log_level_set("vfs_fat_sdmmc", ESP_LOG_NONE);
    esp_err_t err = esp_vfs_fat_sdmmc_mount("/sd", &host, &slot, &config, &card);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No SD card (%s)", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(TAG, "SD card, %llu MB, %d kHz", (unsigned long long)card->csd.capacity * card->csd.sector_size >> 20, card->real_freq_khz);
    return true;
}
