/*
 * 视频流显示（调试模式：USB Serial/JTAG）
 *
 * 数据格式见 video_proto.h；解析在 video_rx.c。
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/usb_serial_jtag.h"
#include "esp_timer.h"

#include "lcd.h"
#include "jpeg_dec.h"
#include "video_proto.h"
#include "video_rx.h"
#include "video_stream.h"
#include "menu.h"
#include "ui_mode.h"

#define VIDEO_TASK_STACK    4096

/* TJpgDec 缩放：0 = 1:1，1 = 1/2，2 = 1/4，3 = 1/8
 * 需要高帧率时让 PC 端发 120 的小图（--res 120），而不是在这里缩小解码 */
#define VIDEO_JPEG_SCALE    0

static volatile int64_t s_last_frame_us = 0;

bool video_show_jpeg(const uint8_t *jpg, size_t len, uint16_t w, uint16_t h)
{
    /* 宽高可以是 240/120/60/30…（由 jpeg_decode_rgb565 按 2 的幂放大到 240x240） */
    if (w == 0 || h == 0 || w != h) {
        return false;
    }
    /* 菜单打开时屏幕归菜单用；视频帧照常 ACK、只是不画 */
    if (menu_is_active()) {
        return true;
    }
    /* 只有“截屏”模式才显示 PC 推来的画面（UP/DN 键切换） */
    if (ui_mode_get() != UI_MODE_MIRROR) {
        return true;
    }
    uint16_t *fb = lcd_get_buffer();
    if (fb == NULL) {
        return false;
    }

    bool ok = jpeg_decode_rgb565(jpg, len, fb, LCD_W, LCD_H, VIDEO_JPEG_SCALE);
    if (!ok) {
        /* 解码失败：填黑，避免屏幕上残留半帧 */
        for (int i = 0; i < LCD_W * LCD_H; i++) {
            fb[i] = 0;
        }
    }
    lcd_flush();

    if (ok) {
        s_last_frame_us = esp_timer_get_time();
    }
    return ok;
}

/* ---------------- 调试模式：USB Serial/JTAG ---------------- */
static void usb_serial_ack(void)
{
    uint8_t ack = VPROTO_ACK;
    usb_serial_jtag_write_bytes(&ack, 1, pdMS_TO_TICKS(100));
}

static void usb_serial_write_cb(const void *data, size_t len)
{
    usb_serial_jtag_write_bytes(data, len, pdMS_TO_TICKS(1000));
}

static void usb_video_task(void *arg)
{
    (void)arg;
    uint8_t buf[512];

    for (;;) {
        int r = usb_serial_jtag_read_bytes(buf, sizeof(buf), portMAX_DELAY);
        if (r > 0) {
            video_rx_feed(buf, (size_t)r, usb_serial_ack);
        }
    }
}

bool video_stream_start(void)
{
    if (!video_rx_init()) {
        printf("!! video_rx init failed\n");
        return false;
    }

    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 8192,
        .tx_buffer_size = 1024,
    };
    esp_err_t err = usb_serial_jtag_driver_install(&cfg);
    if (err != ESP_OK) {
        printf("!! usb_serial_jtag_driver_install failed: %d\n", (int)err);
        return false;
    }
    video_rx_set_writer(usb_serial_write_cb);

    if (xTaskCreate(usb_video_task, "usb_video", VIDEO_TASK_STACK, NULL, 4, NULL) != pdPASS) {
        printf("!! usb_video task create failed\n");
        return false;
    }

    printf("usb video stream ready (debug / USB Serial-JTAG)\n");
    return true;
}

int64_t video_stream_last_frame_us(void)
{
    return s_last_frame_us;
}
