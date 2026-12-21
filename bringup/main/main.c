/*
 * Fish 固件入口
 *
 * 当前只做初始化并启动各功能模块；具体功能都在独立文件里：
 *   lcd.c / lcd.h              显示驱动（ST7789，双缓冲 PSRAM，DMA）
 *   video_stream.c / .h        USB 视频流接收 + JPEG 解码
 *   jpeg_dec.c / .h            解码
 *   video_proto.h              视频帧协议（USB 与 WiFi 共用）
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_system.h"

#include "lcd.h"
#include "video_stream.h"
#include "usb_vendor.h"
#include "bootlog.h"
#include "keys.h"
#include "menu.h"
#include "wifi_prov.h"
#include "wifi_net.h"
#include "fish_anim.h"
#include "fish_legacy.h"
#include "mic.h"
#include "asr.h"
#include "video_play.h"
#include "ui_mode.h"

/*
 * 上电时按住 SET 键（GPIO4）→ 调试模式：USB Serial/JTAG（有 COM 口和日志）
 * 直接上电（不按键）    → USB 模式：TinyUSB Vendor Bulk + WinUSB（无 COM 口）
 */
static bool detect_debug_mode(void)
{
    vTaskDelay(pdMS_TO_TICKS(30));
    return gpio_get_level(KEY_SET) == 0;
}

/* ---------------- 信息打印 ---------------- */
static void print_info(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);

    printf("\n========================================\n");
    printf(" Fish\n");
    printf("========================================\n");
    printf("chip      : ESP32-S3 (model=%d) rev=%d cores=%d\n",
           (int)chip.model, (int)chip.revision, chip.cores);

    uint32_t flash_size = 0;
    if (esp_flash_get_size(NULL, &flash_size) == ESP_OK) {
        printf("flash     : %lu MB\n", (unsigned long)(flash_size / (1024 * 1024)));
    } else {
        printf("flash     : read failed\n");
    }

    size_t psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
    printf("psram     : %u KB\n", (unsigned)(psram / 1024));

    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    printf("mac       : %02X:%02X:%02X:%02X:%02X:%02X\n",
           mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    printf("free heap : %lu\n", (unsigned long)esp_get_free_heap_size());
    printf("========================================\n");
}

static void keys_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << KEY_SET) | (1ULL << KEY_UP) | (1ULL << KEY_DN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);
}

/* ---------------- 主程序 ---------------- */
void app_main(void)
{
    keys_init();
    bool debug_mode = detect_debug_mode();

    /* 先把上一次启动的日志打到串口（此时还没切 USB，串口可用），再清空记录本次 */
    bootlog_dump_and_reset();
    bootlog_printf("boot: mode=%s\n", debug_mode ? "debug" : "usb");

    printf("\nmode: %s\n", debug_mode ? "debug (USB Serial-JTAG)"
                                       : "usb (Vendor Bulk / WinUSB)");
    print_info();

    bool lcd_ok = lcd_init();
    bootlog_printf("lcd: %s\n", lcd_ok ? "OK" : "FAILED");
    printf("lcd init : %s\n", lcd_ok ? "OK" : "FAILED");

    if (lcd_ok) {
        if (debug_mode) {
            /* 调试模式：USB Serial/JTAG，PC 用 COM 口 */
            video_stream_start();
            lcd_fill(0x001F);   /* 蓝屏：调试模式 */
        } else {
            /* USB 模式：TinyUSB Vendor Bulk，PC 用 WinUSB，无 COM 口 */
            bool usb_ok = usb_vendor_start();
            bootlog_printf("usb_vendor_start: %s\n", usb_ok ? "OK" : "FAILED");
            lcd_fill(usb_ok ? 0x07E0 : 0xF800);   /* 绿屏：USB 模式启动成功；红屏：失败 */
        }
    }

    /*
     * WiFi 开关：
     *   0 = 不初始化 WiFi
     *   1 = 初始化 WiFi；开机是否自动连接看 wifi_prov.c 里的 WIFI_AUTO_CONNECT
     * 调试模式（按住 SET 上电，USB Serial/JTAG）下不初始化、不连接 WiFi
     * （WiFi 只在 USB 模式 / 正常使用时启用）
     */
#define ENABLE_WIFI 1
#if ENABLE_WIFI
    if (!debug_mode) {
        wifi_prov_init();
        /* WiFi 网络：UDP 7000 发现 + TCP 8888 视频推流 */
        wifi_net_start();
    } else {
        printf("wifi: skipped (debug mode)\n");
    }
#endif
    /* 内置素材：鱼骨动画（无视频流时显示） */
    if (lcd_ok) {
        /* 只显示像素鱼缸（鱼骨动画不再启动）；没有鱼时显示空缸布景 */
        fish_legacy_start();
        /* PDM 麦克风声控：大声受惊，久静睡觉 */
        mic_start();
        /* 联网语音识别（可选）：参数由 PC app 配置 */
        asr_start();
        /* 本地视频播放（UP/DN 键切到 “Play video” 时播放 flash 里的 FVID） */
        video_play_start();
    }

    /* 按键菜单 */
    if (lcd_ok) {
        menu_start();
    }

    /* 背光最后再开：等启动画面（启动色 / 鱼缸首帧）真正刷到屏上再点亮，避免上电花屏 */
    if (lcd_ok) {
        vTaskDelay(pdMS_TO_TICKS(150));
        lcd_backlight_on();
    }

    /* 功能都在独立任务里运行，主任务空闲即可 */
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
