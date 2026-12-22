/*
 * 视频帧解析（与传输方式无关）
 *
 * USB Serial/JTAG（调试模式）和 USB Vendor Bulk（USB 模式）都往这里喂字节流。
 * 解析到一帧完整数据后调用 video_show_jpeg()，并回调 ack_cb 通知对端。
 */
#ifndef VIDEO_RX_H
#define VIDEO_RX_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*video_rx_ack_cb_t)(void);
/* 往对端写数据（用于回 WiFi 扫描结果），由各传输层设置 */
typedef void (*video_rx_write_cb_t)(const void *data, size_t len);

bool video_rx_init(void);
void video_rx_feed(const uint8_t *data, size_t len, video_rx_ack_cb_t ack_cb);
/* 同 video_rx_feed，但临时改用指定的 writer 回文本（WiFi TCP 用） */
void video_rx_feed_ex(const uint8_t *data, size_t len, video_rx_ack_cb_t ack_cb,
                      video_rx_write_cb_t writer);
/* 新连接时重置解析状态机 */
void video_rx_reset(void);
void video_rx_set_writer(video_rx_write_cb_t cb);
uint32_t video_rx_frames(void);
uint32_t video_rx_errors(void);

#ifdef __cplusplus
}
#endif

#endif /* VIDEO_RX_H */
