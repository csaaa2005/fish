/*
 * USB 模式：TinyUSB Vendor Bulk（WinUSB 自动绑定）
 *
 * 设备枚举为厂商自定义类（0xFF），带 2 个 Bulk 端点（IN 0x81 / OUT 0x02）。
 * 通过 Microsoft OS 2.0 描述符（BOS）声明 Compatible ID "WINUSB" 和
 * DeviceInterfaceGUIDs，Windows 会自动绑定 winusb.sys，无需安装驱动、没有 COM 口。
 *
 * 数据格式与调试模式（USB Serial/JTAG）完全相同，见 video_proto.h。
 * PC 侧按 DeviceInterfaceGUID 枚举设备，用 WinUSB 管道读写。
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "tinyusb.h"
#include "tinyusb_default_config.h"
#include "tusb.h"

#include "hal/usb_serial_jtag_ll.h"

#include "video_proto.h"
#include "video_rx.h"
#include "usb_vendor.h"
#include "bootlog.h"

#define FISH_USB_VID   0x303A
#define FISH_USB_PID   0x8001

/* WinUSB 设备接口 GUID（PC 侧 Delphi 程序按它枚举） */
#define FISH_WINUSB_GUID_STR  "5A3B2C1D-4E6F-4A7B-8C9D-0E1F2A3B4C5D"

/* MS OS 2.0 描述符集 */
#define MS_OS_20_DESC_LEN       0xA2
#define MS_OS_20_VENDOR_CODE    1
#define BOS_TOTAL_LEN           (TUD_BOS_DESC_LEN + TUD_BOS_MICROSOFT_OS_DESC_LEN)

/* ---------------- 设备描述符 ---------------- */
static const tusb_desc_device_t s_device_desc = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0201,
    .bDeviceClass = 0x00,
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = FISH_USB_VID,
    .idProduct = FISH_USB_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 0x01,
    .iProduct = 0x02,
    .iSerialNumber = 0x03,
    .bNumConfigurations = 0x01,
};

/* ---------------- 配置描述符 ----------------
 * 1 个 vendor 接口（0xFF），2 个 Bulk 端点：
 *   EP 0x81 IN  / EP 0x02 OUT，最大包长 64（Full Speed）
 */
#define FISH_CONFIG_LEN   (9 + 9 + 7 + 7)

static const uint8_t s_config_desc[] = {
    /* Configuration */
    0x09, 0x02, (uint8_t)(FISH_CONFIG_LEN), (uint8_t)(FISH_CONFIG_LEN >> 8),
    0x01,       /* bNumInterfaces */
    0x01,       /* bConfigurationValue */
    0x00,       /* iConfiguration */
    0x80,       /* bmAttributes: bus powered */
    0x32,       /* bMaxPower = 100 mA */

    /* Interface 0: vendor specific */
    0x09, 0x04, 0x00, 0x00, 0x02, 0xFF, 0x00, 0x00, 0x00,

    /* Endpoint IN 0x81: bulk, 64 */
    0x07, 0x05, 0x81, 0x02, 0x40, 0x00, 0x00,

    /* Endpoint OUT 0x02: bulk, 64 */
    0x07, 0x05, 0x02, 0x02, 0x40, 0x00, 0x00,
};

/* ---------------- 字符串描述符 ---------------- */
static const char *s_string_desc[] = {
    (const char[]){ 0x09, 0x04 },   /* 0: langid */
    "Fish",                         /* 1: Manufacturer */
    "Fish Display",                 /* 2: Product */
    "0001",                         /* 3: Serial */
};

/* ---------------- BOS / MS OS 2.0（WinUSB 自动绑定） ---------------- */
static const uint8_t s_desc_bos[] = {
    TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
    TUD_BOS_MS_OS_20_DESCRIPTOR(MS_OS_20_DESC_LEN, MS_OS_20_VENDOR_CODE),
};

static const uint8_t s_ms_os_20[] = {
    /* Set header: length, type, windows version, total length */
    U16_TO_U8S_LE(0x000A), U16_TO_U8S_LE(MS_OS_20_SET_HEADER_DESCRIPTOR),
    U32_TO_U8S_LE(0x06030000), U16_TO_U8S_LE(MS_OS_20_DESC_LEN),

    /* Compatible ID descriptor: length, type, compatible ID, sub compatible ID */
    U16_TO_U8S_LE(0x0014), U16_TO_U8S_LE(MS_OS_20_FEATURE_COMPATBLE_ID),
    'W', 'I', 'N', 'U', 'S', 'B', 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,

    /* Registry property descriptor: length, type */
    U16_TO_U8S_LE(MS_OS_20_DESC_LEN - 0x0A - 0x14),
    U16_TO_U8S_LE(MS_OS_20_FEATURE_REG_PROPERTY),
    U16_TO_U8S_LE(0x0007), U16_TO_U8S_LE(0x002A),
    'D', 0x00, 'e', 0x00, 'v', 0x00, 'i', 0x00, 'c', 0x00, 'e', 0x00,
    'I', 0x00, 'n', 0x00, 't', 0x00, 'e', 0x00, 'r', 0x00, 'f', 0x00,
    'a', 0x00, 'c', 0x00, 'e', 0x00, 'G', 0x00, 'U', 0x00, 'I', 0x00,
    'D', 0x00, 's', 0x00, 0x00, 0x00,
    U16_TO_U8S_LE(0x0050),
    /* bPropertyData: "{5A3B2C1D-4E6F-4A7B-8C9D-0E1F2A3B4C5D}" */
    '{', 0x00, '5', 0x00, 'A', 0x00, '3', 0x00, 'B', 0x00, '2', 0x00,
    'C', 0x00, '1', 0x00, 'D', 0x00, '-', 0x00, '4', 0x00, 'E', 0x00,
    '6', 0x00, 'F', 0x00, '-', 0x00, '4', 0x00, 'A', 0x00, '7', 0x00,
    'B', 0x00, '-', 0x00, '8', 0x00, 'C', 0x00, '9', 0x00, 'D', 0x00,
    '-', 0x00, '0', 0x00, 'E', 0x00, '1', 0x00, 'F', 0x00, '2', 0x00,
    'A', 0x00, '3', 0x00, 'B', 0x00, '4', 0x00, 'C', 0x00, '5', 0x00,
    'D', 0x00, '}', 0x00, 0x00, 0x00, 0x00, 0x00,
};

TU_VERIFY_STATIC(sizeof(s_ms_os_20) == MS_OS_20_DESC_LEN, "MS OS 2.0 descriptor size mismatch");
TU_VERIFY_STATIC(sizeof(s_desc_bos) == BOS_TOTAL_LEN, "BOS descriptor size mismatch");
TU_VERIFY_STATIC(sizeof(s_config_desc) == FISH_CONFIG_LEN, "config descriptor size mismatch");

/* ---------------- TinyUSB 回调 ---------------- */
const uint8_t *tud_descriptor_bos_cb(void)
{
    return s_desc_bos;
}

/* Windows 查询 MS OS 2.0 描述符：bRequest = vendor code, wIndex = 7 */
bool tud_vendor_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                tusb_control_request_t const *request)
{
    if (stage != CONTROL_STAGE_SETUP) {
        return true;
    }
    if (request->bmRequestType_bit.type == TUSB_REQ_TYPE_VENDOR &&
        request->bRequest == MS_OS_20_VENDOR_CODE &&
        request->wIndex == 7) {
        return tud_control_xfer(rhport, request,
                                (void *)(uintptr_t)s_ms_os_20, MS_OS_20_DESC_LEN);
    }
    return false;
}

/* ---------------- 数据传输 ---------------- */
static void vendor_ack(void)
{
    if (!tud_mounted()) {
        return;
    }
    uint8_t ack = VPROTO_ACK;
    tud_vendor_write(&ack, 1);
    tud_vendor_write_flush();
}

/* PC 请求扫描时，把 AP 列表文本回过去 */
static void vendor_write_bytes(const void *data, size_t len)
{
    if (!tud_mounted()) {
        return;
    }
    /* TX FIFO 只有 CONFIG_TINYUSB_VENDOR_TX_BUFSIZE（1024）字节：
     * tud_vendor_write 一次写不下的部分会丢，必须分多次写并 flush。
     * （GETSPR 的手绘鱼十六进制数据 ~2.3 KB，之前只发出去 1 KB → PC 等 #END 卡死） */
    const uint8_t *p = (const uint8_t *)data;
    size_t left = len;
    int guard = 0;
    while (left > 0) {
        uint32_t n = tud_vendor_write(p, (uint32_t)left);
        if (n > 0) {
            p += n;
            left -= n;
            guard = 0;
        }
        tud_vendor_write_flush();
        if (n == 0) {
            vTaskDelay(1);
            if (++guard > 3000) {
                printf("usb: vendor_write timeout (%u left)\n", (unsigned)left);
                break;
            }
        }
    }
}

static void usb_vendor_task(void *arg)
{
    (void)arg;
    uint8_t buf[512];
    bool logged_mount = false;
    uint32_t last_stat = xTaskGetTickCount();

    bootlog_printf("vendor task start\n");
    for (;;) {
        if (!logged_mount && tud_mounted()) {
            logged_mount = true;
            bootlog_printf("vendor mounted\n");
        }
        uint32_t avail = tud_vendor_available();
        if (avail > 0) {
            uint32_t n = tud_vendor_read(buf, sizeof(buf));
            if (n > 0) {
                video_rx_feed(buf, n, vendor_ack);
            }
        } else {
            /* 注意：FREERTOS_HZ=100 时 pdMS_TO_TICKS(1)==0，vTaskDelay(0) 不会真正阻塞，
               会让同优先级/更高优先级任务饿死 IDLE → task_wdt。所以直接用 1 tick。 */
            vTaskDelay(1);
        }

        /* 每秒打印一次收帧统计（UART0 控制台），便于判断闪烁是否来自解码失败 */
        if ((xTaskGetTickCount() - last_stat) >= pdMS_TO_TICKS(1000)) {
            last_stat = xTaskGetTickCount();
            printf("video: frames=%lu errors=%lu\n",
                   (unsigned long)video_rx_frames(),
                   (unsigned long)video_rx_errors());
        }
    }
}

bool usb_vendor_start(void)
{
    bootlog_printf("usb_vendor_start\n");

    if (!video_rx_init()) {
        bootlog_printf("video_rx_init failed\n");
        printf("!! video_rx init failed\n");
        return false;
    }
    video_rx_set_writer(vendor_write_bytes);

    /*
     * 关键：USB Serial/JTAG 和 USB OTG 共用同一对 D+/D- 焊盘。
     * 控制台用的是 USB Serial/JTAG，它把焊盘（usb_pad_enable）占着；
     * 交给 TinyUSB（OTG）之前必须先把 USJ 的焊盘关掉，
     * 否则 OTG 这边拿不到焊盘，PC 上就看不到枚举。
     * （bus clock 是 RCC 原子宏，这里不动它；只关焊盘即可。）
     */
    usb_serial_jtag_ll_phy_enable_pad(false);
    bootlog_printf("usj pad disabled\n");

    tinyusb_config_t cfg = TINYUSB_DEFAULT_CONFIG();
    cfg.descriptor.device = &s_device_desc;
    cfg.descriptor.full_speed_config = s_config_desc;
    cfg.descriptor.string = (const char **)s_string_desc;
    cfg.descriptor.string_count = sizeof(s_string_desc) / sizeof(s_string_desc[0]);

    esp_err_t err = tinyusb_driver_install(&cfg);
    bootlog_printf("tinyusb_driver_install rc=%d\n", (int)err);
    if (err != ESP_OK) {
        printf("!! tinyusb_driver_install failed: %d\n", (int)err);
        return false;
    }

    if (xTaskCreate(usb_vendor_task, "usb_vendor", 8192, NULL, 4, NULL) != pdPASS) {
        bootlog_printf("vendor task create failed\n");
        printf("!! usb_vendor task create failed\n");
        return false;
    }
    bootlog_printf("vendor task created\n");

    printf("usb vendor ready (VID %04X PID %04X)\n", FISH_USB_VID, FISH_USB_PID);
    return true;
}
