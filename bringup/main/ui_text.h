/*
 * 文字绘制（8x16 ASCII 点阵），画到 240x240 RGB565 帧缓冲里
 */
#ifndef UI_TEXT_H
#define UI_TEXT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UI_W 240
#define UI_H 240
#define UI_CHAR_W 8
#define UI_CHAR_H 16

/* 在 fb 上画一个实心矩形（自动裁剪） */
void ui_fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t color);

/* 在 (x,y) 画字符串 s，前背景色 fg/bg；超出屏幕自动裁剪 */
void ui_text_draw(uint16_t *fb, int x, int y, const char *s,
                  uint16_t fg, uint16_t bg);

/* 一行能放多少个字符 */
#define UI_COLS (UI_W / UI_CHAR_W)

#ifdef __cplusplus
}
#endif

#endif /* UI_TEXT_H */
