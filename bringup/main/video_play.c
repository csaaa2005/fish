/*
 * 设备本地视频播放：FVID 文件（32 字节头 + (frames+1) 个 uint32 偏移 + JPEG 帧序列）
 * 存在 assets 分区 VIDEO_FLASH_BASE = 0x8000 之后（手绘像素槽 8×4KB 之后）。
 * 只有 ui_mode == UI_MODE_VIDEO 时播放（UP/DN 键切换）；循环播放，无声音。
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"

#include "lcd.h"
#include "jpeg_dec.h"
#include "menu.h"
#include "ui_mode.h"
#include "video_play.h"

#define VID_MAX_FRAME   (64 * 1024)

typedef struct {
    char magic[4];      /* "FVID" */
    uint8_t ver;        /* 1 */
    uint8_t pad;
    uint16_t width;
    uint16_t height;
    uint16_t fps;
    uint16_t frames;
    uint16_t pad2;
    uint32_t data_offset;
    uint32_t total_size;
    uint32_t reserved0;
    uint32_t reserved1;
} fvid_hdr_t;          /* 32 bytes */

static const esp_partition_t *s_part = NULL;
static fvid_hdr_t s_hdr;
static bool s_hdr_ok = false;
static volatile bool s_uploading = false;
static volatile uint32_t s_upload_ms = 0;

/* 上传视频期间为 true：让鱼缸等显示任务让出 CPU（8 秒没新分片就自动解除） */
bool video_play_uploading(void)
{
    if (!s_uploading) {
        return false;
    }
    const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if ((uint32_t)(now - s_upload_ms) > 8000u) {
        s_uploading = false;
        return false;
    }
    return true;
}

static const esp_partition_t *vid_part(void)
{
    if (s_part == NULL) {
        s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                          ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "assets");
    }
    return s_part;
}

bool video_play_check(void)
{
    const esp_partition_t *p = vid_part();
    if (p == NULL) {
        s_hdr_ok = false;
        return false;
    }
    fvid_hdr_t h;
    if (esp_partition_read(p, VIDEO_FLASH_BASE, &h, sizeof(h)) != ESP_OK) {
        s_hdr_ok = false;
        return false;
    }
    const uint32_t min_off = (uint32_t)sizeof(h) + ((uint32_t)h.frames + 1u) * 4u;
    if (memcmp(h.magic, "FVID", 4) != 0 || h.ver != 1 ||
        h.width != LCD_W || h.height != LCD_H ||
        h.frames == 0 || h.fps == 0 || h.fps > 60 ||
        h.total_size > VIDEO_FLASH_MAX || h.total_size < min_off ||
        h.data_offset < min_off || h.data_offset >= h.total_size) {
        s_hdr_ok = false;
        return false;
    }
    s_hdr = h;
    s_hdr_ok = true;
    return true;
}

int video_play_frames(void)
{
    return s_hdr_ok ? (int)s_hdr.frames : 0;
}

int video_play_fps(void)
{
    return s_hdr_ok ? (int)s_hdr.fps : 0;
}

uint32_t video_play_size(void)
{
    return s_hdr_ok ? s_hdr.total_size : 0;
}

/* PC 上传分片：payload 来自 VPROTO_TYPE_VIDEO 帧 [off u32][total u32][data…] */
void video_play_upload(uint32_t off, uint32_t total, const uint8_t *data, size_t len)
{
    const esp_partition_t *p = vid_part();
    if (p == NULL || data == NULL || total == 0 || total > VIDEO_FLASH_MAX) {
        return;
    }
    if (off > total || len > (size_t)(total - off)) {
        return;
    }
    s_uploading = true;
    s_upload_ms = (uint32_t)(esp_timer_get_time() / 1000);
    if (off == 0) {
        size_t erase_len = ((size_t)total + 4095u) & ~(size_t)4095u;
        if (VIDEO_FLASH_BASE + erase_len > p->size) {
            return;
        }
        s_hdr_ok = false;
        esp_err_t e = esp_partition_erase_range(p, VIDEO_FLASH_BASE, erase_len);
        printf("video: upload start total=%u erase=%u -> %d\n",
               (unsigned)total, (unsigned)erase_len, (int)e);
        if (e != ESP_OK) {
            return;
        }
    }
    if ((len & 3u) == 0 && (off & 3u) == 0) {
        esp_partition_write(p, VIDEO_FLASH_BASE + off, data, len);
    } else {
        /* esp_partition_write 要 4 字节对齐：尾部补 0 */
        const size_t wlen = (len + 3u) & ~(size_t)3u;
        uint8_t *tmp = (uint8_t *)malloc(wlen);
        if (tmp == NULL) {
            return;
        }
        memcpy(tmp, data, len);
        memset(tmp + len, 0, wlen - len);
        esp_partition_write(p, VIDEO_FLASH_BASE + off, tmp, wlen);
        free(tmp);
    }
    if (off + len >= total) {
        s_uploading = false;
        printf("video: upload done total=%u\n", (unsigned)total);
        if (video_play_check()) {
            printf("video: FVID ok frames=%u fps=%u size=%u\n",
                   (unsigned)s_hdr.frames, (unsigned)s_hdr.fps, (unsigned)s_hdr.total_size);
        } else {
            printf("video: FVID check FAILED\n");
        }
    }
}

void video_play_delete(void)
{
    const esp_partition_t *p = vid_part();
    if (p != NULL) {
        esp_partition_erase_range(p, VIDEO_FLASH_BASE, 4096);
    }
    s_hdr_ok = false;
}

static void video_play_task(void *arg)
{
    (void)arg;
    uint8_t *jpg = (uint8_t *)heap_caps_malloc(VID_MAX_FRAME, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (jpg == NULL) {
        jpg = (uint8_t *)malloc(VID_MAX_FRAME);
    }
    int frame = 0;
    int64_t next_us = 0;
    bool active = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5));
        if (ui_mode_get() != UI_MODE_VIDEO || menu_is_active()) {
            active = false;
            continue;
        }
        if (!s_hdr_ok && !video_play_check()) {
            continue;
        }
        if (jpg == NULL) {
            continue;
        }
        const int64_t now = esp_timer_get_time();
        if (!active) {
            active = true;
            frame = 0;
            next_us = now;
        }
        if (now < next_us) {
            continue;
        }
        const esp_partition_t *p = vid_part();
        if (p == NULL) {
            continue;
        }
        uint32_t off = 0, next = 0;
        esp_partition_read(p, VIDEO_FLASH_BASE + sizeof(s_hdr) + (uint32_t)frame * 4u, &off, 4);
        esp_partition_read(p, VIDEO_FLASH_BASE + sizeof(s_hdr) + (uint32_t)(frame + 1) * 4u, &next, 4);
        if (off < s_hdr.data_offset || next <= off || next > s_hdr.total_size ||
            (next - off) > VID_MAX_FRAME) {
            frame = 0;
            next_us = now + 10000;
            continue;
        }
        if (esp_partition_read(p, VIDEO_FLASH_BASE + off, jpg, next - off) == ESP_OK) {
            uint16_t *fb = lcd_get_buffer();
            if (fb != NULL) {
                jpeg_decode_rgb565(jpg, next - off, fb, LCD_W, LCD_H, 0);
                lcd_flush();
            }
        }
        next_us += 1000000 / (int64_t)(s_hdr.fps > 0 ? s_hdr.fps : 12);
        if (next_us < now) {
            next_us = now;   /* 解码跟不上就立即下一帧 */
        }
        frame++;
        if (frame >= (int)s_hdr.frames) {
            frame = 0;
        }
    }
}

bool video_play_start(void)
{
    video_play_check();
    return xTaskCreate(video_play_task, "video_play", 6144, NULL, 3, NULL) == pdPASS;
}
