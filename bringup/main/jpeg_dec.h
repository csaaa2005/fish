/*
 * JPEG 解码（基于 ESP32-S3 ROM 里的 TJpgDec）
 */
#ifndef JPEG_DEC_H
#define JPEG_DEC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 把 JPEG 解码成 dst 指向的 RGB565 像素（ST7789 大端字节序）。
 * 要求图像尺寸与 dst_w x dst_h 一致。
 * scale: 0 = 1:1，1 = 1/2，2 = 1/4，3 = 1/8（解码后由回调放大回 dst 尺寸）
 */
bool jpeg_decode_rgb565(const uint8_t *jpg, size_t len,
                        uint16_t *dst, int dst_w, int dst_h, int scale);

#ifdef __cplusplus
}
#endif

#endif /* JPEG_DEC_H */
