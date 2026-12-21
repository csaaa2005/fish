/*
 * Fish 视频帧协议 —— USB CDC 和 WiFi/TCP 共用同一份数据格式
 *
 * 一帧 = 18 字节头 + payload，全部小端序：
 *
 *   偏移  长度  字段
 *   0     4     magic  "FISH" (0x46 0x49 0x53 0x48)
 *   4     1     version = 1
 *   5     1     type    1 = JPEG, 2 = RGB565(raw)
 *   6     2     width   (uint16 LE)
 *   8     2     height  (uint16 LE)
 *   10    4     seq     (uint32 LE)   帧序号
 *   14    4     len     (uint32 LE)   payload 字节数
 *   18    len   payload
 *
 * 接收端：在字节流中搜索 magic，读满 18 字节头，再读 len 字节 payload。
 */
#ifndef VIDEO_PROTO_H
#define VIDEO_PROTO_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VPROTO_HEADER_LEN   18
#define VPROTO_VERSION      1

#define VPROTO_TYPE_JPEG    1
#define VPROTO_TYPE_RAW565  2
/* 文本配置帧（WiFi 配网）：payload = "SSID=xxx\nPASS=yyy" */
#define VPROTO_TYPE_CFG     3
/* OTA 固件分片：payload = 固件 bin 的连续字节（见 fish_ota.h） */
#define VPROTO_TYPE_OTA     4
/* 手绘自定义鱼像素图：payload = [w][h][size][pad] + w*h*2 RGB565(LE) */
#define VPROTO_TYPE_CUSTOM  5
/* 视频上传到 flash：payload = [u32 off][u32 total][data…]（存 assets 0x8000 之后，FVID） */
#define VPROTO_TYPE_VIDEO   6

/* 设备 → PC 的流控应答：每显示完一帧回 1 字节 ACK，PC 收到后再发下一帧 */
#define VPROTO_ACK          0xA5

typedef struct {
    uint8_t  type;
    uint16_t width;
    uint16_t height;
    uint32_t seq;
    uint32_t len;
} vproto_header_t;

static inline uint16_t vproto_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t vproto_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* 解析 18 字节头（含 magic）。成功返回 true */
static inline bool vproto_parse_header(const uint8_t *h, vproto_header_t *out)
{
    if (h[0] != 'F' || h[1] != 'I' || h[2] != 'S' || h[3] != 'H') {
        return false;
    }
    if (h[4] != VPROTO_VERSION) {
        return false;
    }
    out->type   = h[5];
    out->width  = vproto_le16(h + 6);
    out->height = vproto_le16(h + 8);
    out->seq    = vproto_le32(h + 10);
    out->len    = vproto_le32(h + 14);
    return true;
}

#ifdef __cplusplus
}
#endif

#endif /* VIDEO_PROTO_H */
