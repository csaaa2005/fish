/*
 * LCD (ST7789 240x240, SPI) driver
 *
 * 注意：
 *   - CS 板上接地（常选中），SPI 不控制 CS
 *   - 整屏窗口只在 lcd_init() 里设置一次，之后连续发像素数据，写指针自动回绕
 *   - 双缓冲：两块 240*240*2 帧缓冲都在 PSRAM；一个独立任务负责 DMA 发送，
 *     上层填一块的同时后台发送另一块
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"

#include "lcd.h"

/* ---------------- 内部状态 ---------------- */
static spi_device_handle_t lcd;
static uint16_t *frame[2] = { NULL, NULL };   /* 双缓冲，都在 PSRAM */
static int fill_idx = 0;                      /* 当前用来填的缓冲编号 */
static SemaphoreHandle_t buf_free = NULL;     /* 可填写的缓冲数量（初值 2） */
static SemaphoreHandle_t fill_lock = NULL;    /* 保护 get_buffer→flush 的配对（多生产者） */
static QueueHandle_t ready_q = NULL;          /* 填好、待发送的缓冲编号 */

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);

/* 后台发送任务：把 ready_q 里的缓冲用 DMA 发到屏上 */
static void lcd_send_task(void *arg)
{
    (void)arg;
    int idx;

    while (1) {
        if (xQueueReceive(ready_q, &idx, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        /* 每帧重设窗口：把 GRAM 地址指针复位到 (0,0)。
         * MADCTL 旋转后只靠自动回绕会越写越偏（只刷新大半屏），必须每帧重设。 */
        lcd_set_window(0, 0, LCD_W - 1, LCD_H - 1);
        gpio_set_level(LCD_DC, 1);   /* 0x2C 之后 DC 回到数据模式 */

        uint8_t *p = (uint8_t *)frame[idx];
        size_t left = (size_t)LCD_W * LCD_H * 2;
        while (left > 0) {
            size_t n = left > LCD_DMA_CHUNK ? LCD_DMA_CHUNK : left;
            spi_transaction_t t = {
                .length = n * 8,
                .tx_buffer = p,
                .flags = SPI_TRANS_DMA_USE_PSRAM,   /* 直接 DMA 读 PSRAM */
            };
            spi_device_queue_trans(lcd, &t, portMAX_DELAY);
            spi_transaction_t *ret = NULL;
            spi_device_get_trans_result(lcd, &ret, portMAX_DELAY);
            p += n;
            left -= n;
        }

        /* 这块缓冲发完了，可以给上层再填 */
        xSemaphoreGive(buf_free);
    }
}

/* ---------------- 基础收发 ---------------- */
static void lcd_cmd(uint8_t c)
{
    gpio_set_level(LCD_DC, 0);
    spi_transaction_t t = {
        .length = 8,
        .tx_buffer = &c,
    };
    spi_device_polling_transmit(lcd, &t);
}

static void lcd_data(const void *buf, size_t len)
{
    gpio_set_level(LCD_DC, 1);
    spi_transaction_t t = {
        .length = len * 8,
        .tx_buffer = buf,
    };
    spi_device_polling_transmit(lcd, &t);
}

static void lcd_data1(uint8_t v)
{
    lcd_data(&v, 1);
}

static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    lcd_cmd(0x2A);
    lcd_data1(x0 >> 8); lcd_data1(x0 & 0xFF);
    lcd_data1(x1 >> 8); lcd_data1(x1 & 0xFF);
    lcd_cmd(0x2B);
    lcd_data1(y0 >> 8); lcd_data1(y0 & 0xFF);
    lcd_data1(y1 >> 8); lcd_data1(y1 & 0xFF);
    lcd_cmd(0x2C);
}

/* ---------------- 对外接口 ---------------- */
uint16_t *lcd_get_buffer(void)
{
    if (buf_free == NULL || fill_lock == NULL) {
        return NULL;
    }
    /* 先拿写入锁（多生产者时保证 get→flush 成对），再取空闲缓冲 */
    xSemaphoreTake(fill_lock, portMAX_DELAY);
    /* 没有空闲缓冲就等（说明两块都在发/排队） */
    xSemaphoreTake(buf_free, portMAX_DELAY);
    return frame[fill_idx];
}

void lcd_flush(void)
{
    if (ready_q == NULL || fill_lock == NULL) {
        return;
    }
    int idx = fill_idx;
    fill_idx ^= 1;
    xQueueSend(ready_q, &idx, portMAX_DELAY);
    xSemaphoreGive(fill_lock);
}

void lcd_fill(uint16_t color)
{
    uint16_t swapped = (uint16_t)((color >> 8) | (color << 8));

    uint16_t *buf = lcd_get_buffer();
    if (buf == NULL) {
        return;
    }
    for (int i = 0; i < LCD_W * LCD_H; i++) {
        buf[i] = swapped;
    }
    lcd_flush();
}

bool lcd_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << LCD_DC) | (1ULL << LCD_RST) | (1ULL << LCD_BL),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
    gpio_set_level(LCD_BL, 0);

    spi_bus_config_t bus = {
        .mosi_io_num = LCD_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = LCD_SCK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_DMA_CHUNK,   /* 单次传输 16 KB（硬件上限 32 KB） */
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        printf("!! spi_bus_initialize failed: %d\n", (int)err);
        return false;
    }

    spi_device_interface_config_t dev = {
        .clock_speed_hz = LCD_SPI_CLK_HZ,
        .mode = 3,              /* 与 STM32 工程一致：CPOL=1, CPHA=1 */
        .spics_io_num = -1,     /* CS 板上接地 */
        .queue_size = 1,
    };
    err = spi_bus_add_device(SPI2_HOST, &dev, &lcd);
    if (err != ESP_OK) {
        printf("!! spi_bus_add_device failed: %d\n", (int)err);
        return false;
    }

    int freq_khz = 0;
    spi_device_get_actual_freq(lcd, &freq_khz);
    printf("SPI actual clock : %d kHz\n", freq_khz);

    /* 两块帧缓冲都放 PSRAM（DMA 可访问，驱动会自动处理对齐） */
    for (int i = 0; i < 2; i++) {
        frame[i] = spi_bus_dma_memory_alloc(SPI2_HOST,
                                            (size_t)LCD_W * LCD_H * 2,
                                            MALLOC_CAP_SPIRAM);
        if (frame[i] == NULL) {
            printf("!! frame[%d] alloc in PSRAM failed\n", i);
            return false;
        }
        printf("frame[%d] @ %p (PSRAM)\n", i, (void *)frame[i]);
    }

    buf_free = xSemaphoreCreateCounting(2, 2);
    fill_lock = xSemaphoreCreateMutex();
    ready_q = xQueueCreate(2, sizeof(int));
    if (buf_free == NULL || fill_lock == NULL || ready_q == NULL) {
        printf("!! double buffer sync create failed\n");
        return false;
    }

    /* SDA(GPIO11) 驱动强度调强一级：默认 CAP_2 → CAP_3 */
    gpio_set_drive_capability(LCD_MOSI, GPIO_DRIVE_CAP_3);
    /* SCK(GPIO12) 驱动强度再调弱一级：CAP_1 → CAP_0（最弱） */
    gpio_set_drive_capability(LCD_SCK, GPIO_DRIVE_CAP_0);

    /* 硬件复位：延长低电平时间，释放后再延时一段时间才发命令 */
    gpio_set_level(LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(500));

    /* ---- 新屏初始化序列（按 新屏初始化代码.txt） ---- */
    lcd_cmd(0x11); lcd_data1(0x00);   /* sleep out */
    vTaskDelay(pdMS_TO_TICKS(120));

    /*
     * MADCTL：0x00 = 正常；0x80 = MY（上下翻转）= 旋转 180° + 左右镜像；
     *          0x40 = MX（左右翻转）= 旋转 180° + 上下镜像；
     *          0xC0 = 纯旋转 180°
     * 当前要求：旋转 180° 再镜像（左右镜像）→ 上下翻转 → MY = 0x80
     */
#define LCD_MADCTL_VALUE 0x80
    lcd_cmd(0x36); lcd_data1(LCD_MADCTL_VALUE);
    lcd_cmd(0x3A); lcd_data1(0x05);   /* RGB565 16bit */

    lcd_cmd(0xB2);
    lcd_data1(0x1F); lcd_data1(0x1F); lcd_data1(0x00);
    lcd_data1(0x33); lcd_data1(0x33);

    lcd_cmd(0xB7); lcd_data1(0x00);   /* VGH=12.2V, VGL=-7.16V */
    lcd_cmd(0xBB); lcd_data1(0x3F);
    lcd_cmd(0xC0); lcd_data1(0x2C);
    lcd_cmd(0xC2); lcd_data1(0x01);
    lcd_cmd(0xC3); lcd_data1(0x0F);   /* 4.3V */
    lcd_cmd(0xC4); lcd_data1(0x20);   /* VDV, 0x20:0v */
    lcd_cmd(0xC6); lcd_data1(0x13);
    lcd_cmd(0xD0); lcd_data1(0xA4); lcd_data1(0xA1);
    lcd_cmd(0xD6); lcd_data1(0xA1);   /* sleep in 后，gate 输出为 GND */

    lcd_cmd(0xE0);
    lcd_data1(0xF0); lcd_data1(0x06); lcd_data1(0x0D); lcd_data1(0x0B);
    lcd_data1(0x0A); lcd_data1(0x07); lcd_data1(0x2E); lcd_data1(0x43);
    lcd_data1(0x45); lcd_data1(0x38); lcd_data1(0x14); lcd_data1(0x13);
    lcd_data1(0x25); lcd_data1(0x29);

    lcd_cmd(0xE1);
    lcd_data1(0xF0); lcd_data1(0x07); lcd_data1(0x0A); lcd_data1(0x08);
    lcd_data1(0x07); lcd_data1(0x23); lcd_data1(0x2E); lcd_data1(0x33);
    lcd_data1(0x44); lcd_data1(0x3A); lcd_data1(0x16); lcd_data1(0x17);
    lcd_data1(0x26); lcd_data1(0x2C);

    lcd_cmd(0x21);                    /* Display Inversion On（反白） */
    lcd_cmd(0x29);                    /* Display On */

    /* 整屏窗口只设一次：0,0 - 239,239；之后 DC 保持高，连续发像素即可（指针自动回绕） */
    lcd_set_window(0, 0, LCD_W - 1, LCD_H - 1);
    gpio_set_level(LCD_DC, 1);

    /* 启动后台发送任务 */
    if (xTaskCreate(lcd_send_task, "lcd_send", 4096, NULL, 5, NULL) != pdPASS) {
        printf("!! lcd_send task create failed\n");
        return false;
    }

    gpio_set_level(LCD_BL, 1);
    return true;
}
