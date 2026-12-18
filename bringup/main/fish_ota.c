/*
 * 固件 OTA：把 PC 推来的固件写到下一个 OTA 分区，校验成功后设为启动分区。
 */
#include <string.h>
#include <stdio.h>

#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_err.h"
#include "esp_log.h"

#include "fish_ota.h"

static const char *TAG = "fish_ota";

static esp_ota_handle_t s_handle = 0;
static bool s_active = false;
static const esp_partition_t *s_part = NULL;
static uint32_t s_total = 0;
static uint32_t s_written = 0;

bool fish_ota_begin(uint32_t total_size)
{
    if (s_active) {
        fish_ota_abort();
    }
    s_part = esp_ota_get_next_update_partition(NULL);
    if (s_part == NULL) {
        ESP_LOGE(TAG, "no next update partition");
        return false;
    }
    if (total_size == 0 || total_size > s_part->size) {
        ESP_LOGE(TAG, "bad size %u (partition %u)", (unsigned)total_size,
                 (unsigned)s_part->size);
        return false;
    }
    if (esp_ota_begin(s_part, total_size, &s_handle) != ESP_OK) {
        ESP_LOGE(TAG, "ota_begin failed");
        s_part = NULL;
        return false;
    }
    s_active = true;
    s_total = total_size;
    s_written = 0;
    printf("ota: begin part=%s off=0x%x size=%u\n",
           s_part->label, (unsigned)s_part->address, (unsigned)total_size);
    return true;
}

bool fish_ota_write(const uint8_t *data, uint32_t len)
{
    if (!s_active || data == NULL || len == 0) {
        return false;
    }
    if (s_written + len > s_total) {
        ESP_LOGE(TAG, "ota overflow (%u+%u > %u)", (unsigned)s_written,
                 (unsigned)len, (unsigned)s_total);
        fish_ota_abort();
        return false;
    }
    if (esp_ota_write(s_handle, data, len) != ESP_OK) {
        ESP_LOGE(TAG, "ota_write failed at %u", (unsigned)s_written);
        fish_ota_abort();
        return false;
    }
    s_written += len;
    return true;
}

bool fish_ota_finish(void)
{
    if (!s_active) {
        return false;
    }
    s_active = false;
    if (esp_ota_end(s_handle) != ESP_OK) {
        ESP_LOGE(TAG, "ota_end failed (bad image?)");
        s_part = NULL;
        return false;
    }
    if (s_part == NULL || esp_ota_set_boot_partition(s_part) != ESP_OK) {
        ESP_LOGE(TAG, "set_boot_partition failed");
        s_part = NULL;
        return false;
    }
    printf("ota: end ok, written=%u, boot partition switched\n", (unsigned)s_written);
    s_part = NULL;
    return true;
}

void fish_ota_abort(void)
{
    if (s_active) {
        esp_ota_abort(s_handle);
        s_active = false;
    }
    s_part = NULL;
    s_total = 0;
    s_written = 0;
}
