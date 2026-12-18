/*
 * 视频流接收/显示
 *
 * USB CDC（现在）和 WiFi/TCP（以后）都用 video_proto.h 里的同一份帧格式；
 * 收到一帧 JPEG 后调用 video_show_jpeg() 解码并刷到屏上。
 */
#ifndef VIDEO_STREAM_H
#define VIDEO_STREAM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 启动 USB CDC 接收（装 usb_serial_jtag 驱动 + 创建接收任务） */
bool video_stream_start(void);

/* 解码一帧 JPEG 并显示。USB 和 WiFi 两条通路都调这个 */
bool video_show_jpeg(const uint8_t *jpg, size_t len, uint16_t w, uint16_t h);

/* 最近一次成功显示视频帧的时间（esp_timer_get_time()，微秒）；0 表示还没有 */
int64_t video_stream_last_frame_us(void);

#ifdef __cplusplus
}
#endif

#endif /* VIDEO_STREAM_H */
