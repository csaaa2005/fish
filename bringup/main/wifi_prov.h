/*
 * WiFi 连接管理（STA）+ 凭据保存（NVS）+ 菜单/PC 下发的配网
 */
#ifndef WIFI_PROV_H
#define WIFI_PROV_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    WIFI_ST_DISCONNECTED = 0,
    WIFI_ST_CONNECTING,
    WIFI_ST_CONNECTED,
} wifi_prov_state_t;

bool wifi_prov_init(void);

/* 阻塞扫描，结果按 RSSI 从强到弱排列 */
void wifi_prov_scan(void);
int  wifi_prov_ap_count(void);
const char *wifi_prov_ap_ssid(int idx);
int  wifi_prov_ap_rssi(int idx);

/* 连接并（可选）把 SSID/密码存进 NVS */
bool wifi_prov_connect(const char *ssid, const char *pass, bool save);
/* 忘记已保存的网络 */
void wifi_prov_forget(void);

wifi_prov_state_t wifi_prov_state(void);
const char *wifi_prov_ip(void);
/* 最近一次断开原因（wifi_err_reason_t，0=无） */
int wifi_prov_last_reason(void);

/*
 * USB/TCP 发来的配置帧 payload（文本），格式：
 *   SSID=xxx\nPASS=yyy
 */
bool wifi_prov_handle_cfg(const uint8_t *buf, uint32_t len);

/* 把扫描结果格式化成文本，回给 PC（菜单/PC 选择用）：
 *   FISHAP\n<ssid>|<rssi>\n...\n#END\n
 */
void wifi_prov_format_ap_list(char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_PROV_H */
