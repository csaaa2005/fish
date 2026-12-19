/*
 * WiFi 网络传输：UDP 广播发现 + TCP 视频推流
 *
 *   UDP 7000：PC 发 "FISH_DISCOVER"，设备单播回复
 *             "FISHDEV <name> <ip> <port>\n"
 *   TCP 8888：PC 连进来，按 FISH 帧格式（18 字节头 + payload）发 JPEG；
 *             设备每帧回 1 字节 ACK (0xA5)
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
#include "video_stream.h"
#include "wifi_prov.h"
#include "fish_version.h"
#include "fish_legacy.h"
#include "wifi_net.h"

#define NET_UDP_PORT      7000
#define NET_TCP_PORT      8888
#define NET_MAX_PAYLOAD   (128 * 1024)
#define NET_RX_CHUNK      4096
#define NET_DEV_NAME      "fish-screen"

static const char *TAG = "wifi_net";

/* ---------------- FISH 帧解析（TCP 专用） ---------------- */

typedef enum {
    NST_SYNC = 0,
    NST_HEADER,
    NST_PAYLOAD,
} net_rx_state_t;

static uint8_t *s_payload = NULL;
static uint8_t  s_hdr[VPROTO_HEADER_LEN];
static net_rx_state_t s_state = NST_SYNC;
static int      s_sync_pos = 0;
static int      s_hdr_pos = 0;
static uint32_t s_need = 0;
static uint32_t s_got = 0;
static uint8_t  s_type = 0;
static uint16_t s_w = 0;
static uint16_t s_h = 0;
static int      s_client = -1;

static void tcp_reset_rx(void)
{
    s_state = NST_SYNC;
    s_sync_pos = 0;
    s_hdr_pos = 0;
    s_need = 0;
    s_got = 0;
}

static void tcp_send_ack(void)
{
    if (s_client >= 0) {
        uint8_t ack = VPROTO_ACK;
        send(s_client, &ack, 1, 0);
    }
}

static void tcp_feed(const uint8_t *data, size_t len)
{
    static const uint8_t magic[4] = { 'F', 'I', 'S', 'H' };

    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];

        switch (s_state) {
        case NST_SYNC:
            if (b == magic[s_sync_pos]) {
                s_hdr[s_sync_pos] = b;
                s_sync_pos++;
                if (s_sync_pos == 4) {
                    s_sync_pos = 0;
                    s_hdr_pos = 4;
                    s_state = NST_HEADER;
                }
            } else {
                s_sync_pos = (b == magic[0]) ? 1 : 0;
                if (s_sync_pos == 1) {
                    s_hdr[0] = b;
                }
            }
            break;

        case NST_HEADER:
            s_hdr[s_hdr_pos++] = b;
            if (s_hdr_pos >= VPROTO_HEADER_LEN) {
                vproto_header_t h;
                if (vproto_parse_header(s_hdr, &h) &&
                    h.len > 0 && h.len <= NET_MAX_PAYLOAD) {
                    s_type = h.type;
                    s_w = h.width;
                    s_h = h.height;
                    s_need = h.len;
                    s_got = 0;
                    s_state = NST_PAYLOAD;
                } else {
                    tcp_reset_rx();
                }
            }
            break;

        case NST_PAYLOAD:
            s_payload[s_got++] = b;
            if (s_got >= s_need) {
                if (s_type == VPROTO_TYPE_JPEG) {
                    video_show_jpeg(s_payload, s_need, s_w, s_h);
                } else if (s_type == VPROTO_TYPE_CFG && s_need > 8 &&
                           memcmp(s_payload, "FISHDEL ", 8) == 0) {
                    int slot = -1;
                    char tbuf[16];
                    size_t n2 = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                    memcpy(tbuf, s_payload, n2);
                    tbuf[n2] = '\0';
                    if (sscanf(tbuf, "FISHDEL %d", &slot) == 1) {
                        fish_legacy_remove((uint8_t)slot);
                    }
                } else if (s_type == VPROTO_TYPE_CFG && s_need > 6 &&
                           memcmp(s_payload, "SPEED ", 6) == 0) {
                    int lv = -1;
                    char tbuf[16];
                    size_t n2 = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                    memcpy(tbuf, s_payload, n2);
                    tbuf[n2] = '\0';
                    if (sscanf(tbuf, "SPEED %d", &lv) == 1) {
                        fish_legacy_set_speed((uint8_t)lv);
                    }
                } else if (s_type == VPROTO_TYPE_CFG && s_need > 5 &&
                           memcmp(s_payload, "FISH ", 5) == 0) {
                    /* WiFi TCP 加鱼：只回 ACK，不回文本（PC 的 TCP 只读 ACK） */
                    char tbuf[48];
                    int sp = -1, sz = 1, col = 0;
                    size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                    memcpy(tbuf, s_payload, n);
                    tbuf[n] = '\0';
                    if (sscanf(tbuf, "FISH %d %d %d", &sp, &sz, &col) == 3 &&
                        sp >= 0 && sp < 28) {
                        fish_legacy_add((uint8_t)sp, (uint8_t)sz, (uint8_t)col);
                    }
                }
                tcp_send_ack();
                s_state = NST_SYNC;
                s_sync_pos = 0;
                s_hdr_pos = 0;
            }
            break;
        }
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
                tcp_reset_rx();
                printf("wifi_net: tcp client connected\n");
            }
        }

        if (s_client >= 0 && FD_ISSET(s_client, &rfds)) {
            int n = recv(s_client, rxbuf, NET_RX_CHUNK, 0);
            if (n > 0) {
                tcp_feed(rxbuf, (size_t)n);
            } else {
                printf("wifi_net: tcp client disconnected\n");
                close(s_client);
                s_client = -1;
                tcp_reset_rx();
            }
        }
    }
}

bool wifi_net_start(void)
{
    if (s_payload == NULL) {
        s_payload = heap_caps_malloc(NET_MAX_PAYLOAD, MALLOC_CAP_SPIRAM);
    }
    if (s_payload == NULL) {
        ESP_LOGE(TAG, "payload alloc failed");
        return false;
    }
    xTaskCreate(wifi_net_task, "wifi_net", 6144, NULL, 4, NULL);
    return true;
}
