/*
 * WiFi 网络传输：UDP 广播发现 + TCP 视频推流 / CFG 文本命令
 *
 *   UDP 7000：PC / 手机发 "FISH_DISCOVER"，设备单播回复
 *             "FISHDEV <name> <ip> <port> <ver>\n"
 *   TCP 8888：连进来后按 FISH 帧格式（18 字节头 + payload），
 *             和 USB 共用 video_rx 的解析：JPEG 显示、CFG 文本回复（\n#END\n）、
 *             手绘鱼 type 5、视频上传 type 6、OTA type 4 都走同一套处理。
 *             每帧处理完回 1 字节 ACK (0xA5)。
 */
#include <string.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lwip/sockets.h"
#include "lwip/errno.h"

#include "esp_heap_caps.h"
#include "esp_log.h"

#include "video_proto.h"
#include "video_rx.h"
#include "wifi_prov.h"
#include "fish_version.h"
#include "wifi_net.h"

#define NET_UDP_PORT      7000
#define NET_TCP_PORT      8888
#define NET_RX_CHUNK      4096
#define NET_DEV_NAME      "fish-screen"

static const char *TAG = "wifi_net";

static int s_client = -1;

static void tcp_send_ack(void)
{
    if (s_client >= 0) {
        uint8_t ack = VPROTO_ACK;
        send(s_client, &ack, 1, 0);
    }
}

/* CFG 文本回复（video_rx 里的 s_writer）→  TCP 客户端 */
static void tcp_writer(const void *data, size_t len)
{
    if (s_client < 0 || data == NULL) {
        return;
    }
    const uint8_t *p = (const uint8_t *)data;
    size_t left = len;
    while (left > 0) {
        int n = send(s_client, p, left, 0);
        if (n <= 0) {
            break;
        }
        p += n;
        left -= (size_t)n;
    }
}

/* ---------------- 任务 ---------------- */

static void wifi_net_task(void *arg)
{
    (void)arg;
    uint8_t *rxbuf = heap_caps_malloc(NET_RX_CHUNK, MALLOC_CAP_8BIT);
    if (rxbuf == NULL) {
        ESP_LOGE(TAG, "rxbuf alloc failed");
        vTaskDelete(NULL);
        return;
    }

    int udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    int srv = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    int opt = 1;

    if (udp >= 0) {
        setsockopt(udp, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        addr.sin_port = htons(NET_UDP_PORT);
        if (bind(udp, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            ESP_LOGE(TAG, "udp bind failed errno=%d", errno);
            close(udp);
            udp = -1;
        }
    }

    if (srv >= 0) {
        setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
        addr.sin_port = htons(NET_TCP_PORT);
        if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
            ESP_LOGE(TAG, "tcp bind failed errno=%d", errno);
            close(srv);
            srv = -1;
        } else if (listen(srv, 2) < 0) {
            ESP_LOGE(TAG, "tcp listen failed errno=%d", errno);
            close(srv);
            srv = -1;
        }
    }

    printf("wifi_net: ready (UDP %d, TCP %d)\n", NET_UDP_PORT, NET_TCP_PORT);

    for (;;) {
        if (udp < 0 && srv < 0) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }

        fd_set rfds;
        FD_ZERO(&rfds);
        int maxfd = 0;
        if (udp >= 0) {
            FD_SET(udp, &rfds);
            if (udp > maxfd) maxfd = udp;
        }
        if (srv >= 0) {
            FD_SET(srv, &rfds);
            if (srv > maxfd) maxfd = srv;
        }
        if (s_client >= 0) {
            FD_SET(s_client, &rfds);
            if (s_client > maxfd) maxfd = s_client;
        }

        struct timeval tv;
        tv.tv_sec = 1;
        tv.tv_usec = 0;
        int r = select(maxfd + 1, &rfds, NULL, NULL, &tv);
        if (r <= 0) {
            continue;
        }

        if (udp >= 0 && FD_ISSET(udp, &rfds)) {
            struct sockaddr_in from;
            socklen_t fl = sizeof(from);
            char buf[64];
            int n = recvfrom(udp, buf, sizeof(buf) - 1, 0,
                             (struct sockaddr *)&from, &fl);
            if (n > 0) {
                buf[n] = 0;
                if (n >= 4 && memcmp(buf, "FISH", 4) == 0) {
                    char resp[96];
                    snprintf(resp, sizeof(resp), "FISHDEV %s %s %d %s\n",
                             NET_DEV_NAME, wifi_prov_ip(), NET_TCP_PORT, FISH_FW_VERSION);
                    sendto(udp, resp, strlen(resp), 0,
                           (struct sockaddr *)&from, fl);
                    printf("wifi_net: discover from %s\n", inet_ntoa(from.sin_addr));
                }
            }
        }

        if (srv >= 0 && FD_ISSET(srv, &rfds)) {
            struct sockaddr_in cli;
            socklen_t cl = sizeof(cli);
            int c = accept(srv, (struct sockaddr *)&cli, &cl);
            if (c >= 0) {
                if (s_client >= 0) {
                    close(s_client);
                }
                s_client = c;
                video_rx_reset();
                printf("wifi_net: tcp client connected\n");
            }
        }

        if (s_client >= 0 && FD_ISSET(s_client, &rfds)) {
            int n = recv(s_client, rxbuf, NET_RX_CHUNK, 0);
            if (n > 0) {
                /* 与 USB 同一套解析：JPEG / CFG / 手绘鱼 / 视频上传 / OTA */
                video_rx_feed_ex(rxbuf, (size_t)n, tcp_send_ack, tcp_writer);
            } else {
                printf("wifi_net: tcp client disconnected\n");
                close(s_client);
                s_client = -1;
                video_rx_reset();
            }
        }
    }
}

bool wifi_net_start(void)
{
    if (!video_rx_init()) {
        ESP_LOGE(TAG, "video_rx_init failed");
        return false;
    }
    if (xTaskCreate(wifi_net_task, "wifi_net", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "task create failed");
        return false;
    }
    return true;
}
