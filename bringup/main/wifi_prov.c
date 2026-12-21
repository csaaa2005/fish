/*
 * WiFi 连接管理（STA）
 *  - 配网信息存 NVS（命名空间 fishwifi: ssid / pass）
 *  - 扫描结果按 RSSI 排序，给菜单用
 *  - 也接受 PC 通过 USB 发来的文本配置帧
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include "nvs.h"

#include "wifi_prov.h"
#include "menu.h"

#define NVS_NS      "fishwifi"
#define MAX_APS     16
#define CONNECT_RETRY 3

/* 1 = 开机自动连接已保存的 WiFi；0 = 只初始化 WiFi 栈、不自动连接 */
#define WIFI_AUTO_CONNECT 1

static const char *TAG = "wifi_prov";

static wifi_ap_record_t s_aps[MAX_APS];
static int s_ap_count = 0;
static int s_scan_err = 0;   /* 最近一次扫描的错误码（0 = OK） */

static volatile wifi_prov_state_t s_state = WIFI_ST_DISCONNECTED;
static char s_ip[16] = "";
static SemaphoreHandle_t s_reconn_sem = NULL;   /* 断开后通知重连任务 */
static volatile bool s_manual_disconnect = false;   /* Forget 之后不要再自动重连 */
static volatile bool s_scanning = false;   /* 扫描期间不要重连（会打断扫描） */
static volatile bool s_ap_connected = false;   /* 已关联 AP（STA_CONNECTED），IP 可能还没到 */
static bool s_fail_shown = false;
static volatile int s_last_reason = 0;   /* 最近一次断开原因（给 PC 显示连接失败原因） */

static char s_saved_ssid[33] = "";
static char s_saved_pass[65] = "";

/* ---------------- NVS 凭据 ---------------- */

static void save_creds(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_str(h, "ssid", ssid);
        nvs_set_str(h, "pass", pass);
        nvs_commit(h);
        nvs_close(h);
    }
    snprintf(s_saved_ssid, sizeof(s_saved_ssid), "%s", ssid);
    snprintf(s_saved_pass, sizeof(s_saved_pass), "%s", pass);
}

static bool load_creds(void)
{
    nvs_handle_t h;
    size_t len;
    bool ok = false;

    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    len = sizeof(s_saved_ssid);
    if (nvs_get_str(h, "ssid", s_saved_ssid, &len) == ESP_OK && s_saved_ssid[0] != '\0') {
        len = sizeof(s_saved_pass);
        if (nvs_get_str(h, "pass", s_saved_pass, &len) != ESP_OK) {
            s_saved_pass[0] = '\0';
        }
        ok = true;
    }
    nvs_close(h);
    return ok;
}

/* ---------------- 事件 ---------------- */

/*
 * 重连任务：断开事件只负责通知，真正的 esp_wifi_connect() 在这个任务里做。
 * （之前直接在 esp_timer 回调里调 esp_wifi_connect()，会触发
 *   "Interrupt wdt timeout on CPU0"，卡在 systimer 读取里）
 */
static void wifi_reconn_task(void *arg)
{
    (void)arg;
    for (;;) {
        xSemaphoreTake(s_reconn_sem, portMAX_DELAY);
        vTaskDelay(pdMS_TO_TICKS(3000));
        while (xSemaphoreTake(s_reconn_sem, 0) == pdTRUE) {
            /* 丢掉多余的断开通知 */
        }
        if (s_state != WIFI_ST_CONNECTED && !s_manual_disconnect &&
            !s_scanning && !s_ap_connected) {
            s_state = WIFI_ST_CONNECTING;
            printf("wifi: reconnect\n");
            esp_wifi_connect();
        }
    }
}

/*
 * 看门狗任务：已经关联/连接上 WiFi 但一直拿不到 IP（握手超时 / DHCP 没成功）时，
 * 8 秒后主动断开，交给重连任务重新连（不能一直干等）。
 */
static void wifi_ip_watchdog_task(void *arg)
{
    (void)arg;
    uint32_t since = 0;
    bool waiting = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500));
        if (s_state == WIFI_ST_CONNECTING) {
            if (!waiting) {
                waiting = true;
                since = xTaskGetTickCount();
            } else if ((xTaskGetTickCount() - since) > pdMS_TO_TICKS(8000)) {
                printf("wifi: no ip after 8s, disconnect and retry\n");
                waiting = false;
                esp_wifi_disconnect();
            }
        } else {
            waiting = false;
        }
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        /* 官方例程：STA 启动事件里再 esp_wifi_connect() */
        if (WIFI_AUTO_CONNECT && s_saved_ssid[0] != '\0' && !s_manual_disconnect) {
            s_state = WIFI_ST_CONNECTING;
            printf("wifi: connect (STA_START)\n");
            esp_wifi_connect();
            menu_toast("WiFi: connecting...", 4000);
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        /* 已关联上 AP（握手/拿 IP 还在后面）；置位后重连任务不要再 connect */
        s_ap_connected = true;
        printf("wifi: ap connected\n");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *ev = (wifi_event_sta_disconnected_t *)data;
        int reason = (ev != NULL) ? ev->reason : -1;
        char msg[64];

        s_ap_connected = false;
        s_ip[0] = '\0';
        s_state = WIFI_ST_DISCONNECTED;
        s_last_reason = reason;
        printf("wifi: disconnected reason=%d\n", reason);

        if (s_manual_disconnect) {
            return;
        }

        if (reason == 8) {
            /* WIFI_REASON_ASSOC_LEAVE：我们自己调 esp_wifi_disconnect()（换 AP / PC 重新配置）
             * 触发的断开，不是连接失败，不弹“失败”toast；仍通知重连任务保持一致 */
            if (s_reconn_sem != NULL) {
                xSemaphoreGive(s_reconn_sem);
            }
            return;
        }

        if (!s_fail_shown) {
            s_fail_shown = true;
            snprintf(msg, sizeof(msg), "WiFi: connect failed\nreason=%d", reason);
            menu_toast(msg, 4000);
        }

        /* 通知重连任务（3 秒后重连，一直重试） */
        if (s_reconn_sem != NULL) {
            xSemaphoreGive(s_reconn_sem);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        char msg[64];

        s_fail_shown = false;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_state = WIFI_ST_CONNECTED;
        snprintf(msg, sizeof(msg), "WiFi: connected\n%s", s_ip);
        menu_toast(msg, 5000);
    }
}

/* ---------------- 初始化 ---------------- */

bool wifi_prov_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }
    printf("wifi: nvs_init=%d\n", (int)err);

    err = esp_netif_init();
    printf("wifi: netif_init=%d\n", (int)err);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "netif init failed");
        return false;
    }
    err = esp_event_loop_create_default();
    printf("wifi: event_loop=%d\n", (int)err);
    if (err != ESP_OK) {
        /* 可能已经建过，忽略 */
    }
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    err = esp_wifi_init(&cfg);
    printf("wifi: wifi_init=%d\n", (int)err);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "wifi init failed");
        return false;
    }

    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                        &wifi_event_handler, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                        &wifi_event_handler, NULL, NULL);

    err = esp_wifi_set_mode(WIFI_MODE_STA);
    printf("wifi: set_mode=%d\n", (int)err);
    /* 凭据自己存 NVS（fishwifi），不用 esp_wifi 自己的 nvs */
    esp_wifi_set_storage(WIFI_STORAGE_RAM);

    /*
     * 按官方 station 例程（examples/wifi/getting_started/station）的顺序：
     *   先 set_config（用保存的凭据）→ 再 esp_wifi_start()
     *   → 在 WIFI_EVENT_STA_START 事件里 esp_wifi_connect()
     */
    if (WIFI_AUTO_CONNECT && load_creds()) {
        wifi_config_t wc;
        memset(&wc, 0, sizeof(wc));
        snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%.31s", s_saved_ssid);
        snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%.63s", s_saved_pass);
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        err = esp_wifi_set_config(WIFI_IF_STA, &wc);
        printf("wifi: set_config(init)=%d\n", (int)err);
    }

    err = esp_wifi_start();
    printf("wifi: start=%d\n", (int)err);
    esp_wifi_set_ps(WIFI_PS_NONE);   /* 关省电，连接/收发更稳 */
    /*
     * WiFi 最大发射功率：80 × 0.25 dBm = 20 dBm（最大）。
     * （之前 20 dBm 认证失败是 40MHz 晶振没焊负载电容导致频偏；已焊 12pF 修复，
     *   现在按用户要求验证 20 dBm）
     */
    esp_wifi_set_max_tx_power(80);
    {
        int8_t txp = 0;
        esp_wifi_get_max_tx_power(&txp);
        printf("wifi: max_tx_power=%d (x0.25dBm)\n", (int)txp);
    }

    if (s_reconn_sem == NULL) {
        s_reconn_sem = xSemaphoreCreateBinary();
    }
    if (s_reconn_sem != NULL) {
        xTaskCreate(wifi_reconn_task, "wifi_reconn", 4096, NULL, 3, NULL);
    }
    xTaskCreate(wifi_ip_watchdog_task, "wifi_ipwd", 3072, NULL, 3, NULL);
    return true;
}

/* ---------------- 扫描 ---------------- */

void wifi_prov_scan(void)
{
    wifi_scan_config_t sc = { 0 };
    uint16_t n;
    esp_err_t err = ESP_OK;

    s_ap_count = 0;
    s_scan_err = 0;

    /* 扫描期间暂停自动重连，否则连接尝试会打断扫描（扫到 0 个） */
    s_scanning = true;
    if (s_state == WIFI_ST_CONNECTING) {
        esp_wifi_disconnect();
        /* 等断开真正完成（最多 ~500ms），否则 scan_start 可能因仍在连接被拒 */
        for (int i = 0; i < 50 && s_state == WIFI_ST_CONNECTING; i++) {
            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }

    sc.show_hidden = false;
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    /*
     * 每个信道的驻留时间。原来 scan_time 全 0（用驱动默认），太短来不及收到
     * AP 的回应 → 偶发 0 个 AP。这里显式加长。
     */
    sc.scan_time.active.min = 100;
    sc.scan_time.active.max = 300;
    sc.scan_time.passive = 250;

    /*
     * 主动扫描 2 次；还扫不到就改用被动扫描（只听 AP 信标，不发探测包）。
     * 被动能扫到、主动扫不到 → 说明发射（TX）弱；都扫不到 → 接收/天线问题。
     */
    for (int attempt = 0; attempt < 4; attempt++) {
        if (attempt == 2) {
            sc.scan_type = WIFI_SCAN_TYPE_PASSIVE;
            printf("wifi: passive scan\n");
        }
        n = MAX_APS;
        err = esp_wifi_scan_start(&sc, true);
        printf("wifi: scan_start=%d (try %d%s)\n", (int)err, attempt + 1,
               (attempt >= 2) ? " passive" : "");
        if (err != ESP_OK) {
            s_scan_err = (int)err;
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        err = esp_wifi_scan_get_ap_records(&n, s_aps);
        printf("wifi: scan_get_records=%d n=%u\n", (int)err, (unsigned)n);
        if (err != ESP_OK) {
            s_scan_err = (int)err;
            continue;
        }
        s_scan_err = 0;
        s_ap_count = (int)n;
        if (s_ap_count > 0) {
            break;
        }
    }
    esp_wifi_clear_ap_list();

    /* 按 RSSI 从强到弱排序 */
    for (int i = 1; i < s_ap_count; i++) {
        wifi_ap_record_t t = s_aps[i];
        int j = i - 1;
        while (j >= 0 && s_aps[j].rssi < t.rssi) {
            s_aps[j + 1] = s_aps[j];
            j--;
        }
        s_aps[j + 1] = t;
    }

    /* 扫描结束，恢复自动重连 */
    s_scanning = false;
    if (s_state != WIFI_ST_CONNECTED && !s_manual_disconnect &&
        s_reconn_sem != NULL) {
        xSemaphoreGive(s_reconn_sem);
    }
}

int wifi_prov_ap_count(void)
{
    return s_ap_count;
}

const char *wifi_prov_ap_ssid(int idx)
{
    if (idx < 0 || idx >= s_ap_count) {
        return "";
    }
    return (const char *)s_aps[idx].ssid;
}

int wifi_prov_ap_rssi(int idx)
{
    if (idx < 0 || idx >= s_ap_count) {
        return 0;
    }
    return s_aps[idx].rssi;
}

void wifi_prov_format_ap_list(char *out, size_t out_sz)
{
    size_t pos = 0;
    int w;

    if (out == NULL || out_sz == 0) {
        return;
    }
    out[0] = '\0';

    w = snprintf(out, out_sz, "FISHAP\n");
    if (w > 0 && (size_t)w < out_sz) {
        pos = (size_t)w;
    }

    if (s_scan_err != 0 && pos + 16 < out_sz) {
        w = snprintf(out + pos, out_sz - pos, "ERR=%d\n", s_scan_err);
        if (w > 0 && (size_t)w < out_sz - pos) {
            pos += (size_t)w;
        }
    }

    for (int i = 0; i < s_ap_count && pos + 48 < out_sz; i++) {
        char name[33];
        int k = 0;
        const char *ssid = (const char *)s_aps[i].ssid;

        while (k < 32 && ssid[k] != '\0') {
            char c = ssid[k];
            if ((unsigned char)c < 0x20 || c == '|') {
                c = '?';
            }
            name[k++] = c;
        }
        name[k] = '\0';

        w = snprintf(out + pos, out_sz - pos, "%s|%d\n", name, s_aps[i].rssi);
        if (w <= 0 || (size_t)w >= out_sz - pos) {
            break;
        }
        pos += (size_t)w;
    }

    if (pos + 8 < out_sz) {
        snprintf(out + pos, out_sz - pos, "#END\n");
    }
}

/* ---------------- 连接 / 忘记 ---------------- */

bool wifi_prov_connect(const char *ssid, const char *pass, bool save)
{
    wifi_config_t wc;

    if (ssid == NULL || ssid[0] == '\0') {
        return false;
    }
    memset(&wc, 0, sizeof(wc));
    snprintf((char *)wc.sta.ssid, sizeof(wc.sta.ssid), "%s", ssid);
    snprintf((char *)wc.sta.password, sizeof(wc.sta.password), "%s", pass ? pass : "");
    wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    esp_wifi_disconnect();
    if (esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) {
        return false;
    }
    if (save) {
        save_creds(ssid, pass ? pass : "");
    }

    s_manual_disconnect = false;
    s_fail_shown = false;
    if (s_reconn_sem != NULL) {
        while (xSemaphoreTake(s_reconn_sem, 0) == pdTRUE) {
            /* 清掉旧的断开通知 */
        }
    }
    s_ip[0] = '\0';
    s_ap_connected = false;
    s_state = WIFI_ST_CONNECTING;
    if (esp_wifi_connect() == ESP_OK) {
        menu_toast("WiFi: connecting...", 4000);
        return true;
    }
    return false;
}

void wifi_prov_forget(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_erase_all(h);
        nvs_commit(h);
        nvs_close(h);
    }
    s_saved_ssid[0] = '\0';
    s_saved_pass[0] = '\0';
    s_manual_disconnect = true;
    if (s_reconn_sem != NULL) {
        while (xSemaphoreTake(s_reconn_sem, 0) == pdTRUE) {
            /* 清掉断开通知 */
        }
    }
    esp_wifi_disconnect();
    s_ap_connected = false;
    s_ip[0] = '\0';
    s_state = WIFI_ST_DISCONNECTED;
}

wifi_prov_state_t wifi_prov_state(void)
{
    return s_state;
}

const char *wifi_prov_ip(void)
{
    return s_ip;
}

int wifi_prov_last_reason(void)
{
    return s_last_reason;
}

/* ---------------- PC 下发的文本配置 ---------------- */

bool wifi_prov_handle_cfg(const uint8_t *buf, uint32_t len)
{
    char tmp[256];
    char ssid[33] = "";
    char pass[65] = "";
    int ap_idx = -1;
    char *p;

    if (buf == NULL || len == 0) {
        return false;
    }
    if (len > sizeof(tmp) - 1) {
        len = sizeof(tmp) - 1;
    }
    memcpy(tmp, buf, len);
    tmp[len] = '\0';

    p = tmp;
    while (p != NULL && *p != '\0') {
        char *nl = strchr(p, '\n');
        if (nl != NULL) {
            *nl = '\0';
        }
        if (strncmp(p, "SSID=", 5) == 0) {
            snprintf(ssid, sizeof(ssid), "%s", p + 5);
        } else if (strncmp(p, "PASS=", 5) == 0) {
            snprintf(pass, sizeof(pass), "%s", p + 5);
        } else if (strncmp(p, "AP=", 3) == 0) {
            /* 按上次扫描列表的下标选 SSID（避免 SSID 编码来回转换出问题） */
            ap_idx = atoi(p + 3);
        }
        p = (nl != NULL) ? (nl + 1) : NULL;
    }

    if (ap_idx >= 0 && ap_idx < s_ap_count) {
        snprintf(ssid, sizeof(ssid), "%s", (const char *)s_aps[ap_idx].ssid);
    }
    printf("cfg: ap_idx=%d ap_count=%d ssid='%s' pass_len=%u\n",
           ap_idx, s_ap_count, ssid, (unsigned)strlen(pass));
    if (ssid[0] == '\0') {
        return false;
    }
    return wifi_prov_connect(ssid, pass, true);
}
