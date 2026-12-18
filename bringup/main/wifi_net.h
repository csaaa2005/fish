/*
 * WiFi 网络传输：
 *  - UDP 7000：广播发现（PC 发 "FISH_DISCOVER"，设备单播回 "FISHDEV <name> <ip> <port>\n"）
 *  - TCP 8888：视频推流（PC 连进来，发 FISH 帧 = 18 字节头 + payload；设备每帧回 0xA5）
 */
#ifndef WIFI_NET_H
#define WIFI_NET_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

bool wifi_net_start(void);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_NET_H */
