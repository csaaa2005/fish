/*
 * LCD (ST7789 240x240, SPI) driver — header
 */
#ifndef __LCD_H
#define __LCD_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 配置 ---------------- */
/* 显示 SPI 时钟 */
#define LCD_SPI_CLK_HZ  (40000 * 1000)   /* 40 MHz */

/* ---------------- 引脚 ---------------- */
#define LCD_SCK   12
#define LCD_MOSI  11
#define LCD_DC     9
#define LCD_RST   14
#define LCD_BL    21

#define LCD_W 240
#define LCD_H 240

/* 单次 SPI DMA 硬件上限 32768 字节（SPI_LL_DMA_MAX_BIT_LEN = 1<<18 bit），整帧分块发送 */
#define LCD_DMA_CHUNK  (16 * 1024)

/* ---------------- 接口 ---------------- */
bool lcd_init(void);

/* 双缓冲：取一块可填的缓冲（阻塞直到有空闲），RGB565 240x240 */
uint16_t *lcd_get_buffer(void);
/* 提交刚填好的缓冲，立即返回（DMA 在后台发送） */
void lcd_flush(void);
/* 用单色填满一帧并提交（测试用） */
void lcd_fill(uint16_t color);

#ifdef __cplusplus
}
#endif

#endif /* __LCD_H */
