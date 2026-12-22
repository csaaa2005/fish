/*
 * 视频帧解析（与传输方式无关）
 *
 * 状态机：SYNC（找 "FISH"）→ HEADER（18 字节）→ PAYLOAD（len 字节）→ 解码 → ACK
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include "esp_system.h"

#include "fish_version.h"
#include "fish_ota.h"
#include "fish_legacy.h"
#include "mic.h"
#include "asr.h"
#include "ui_mode.h"
#include "video_play.h"

#include "video_proto.h"
#include "video_stream.h"
#include "video_rx.h"
#include "wifi_prov.h"

#define VIDEO_MAX_PAYLOAD   (128 * 1024)

typedef enum {
    ST_SYNC = 0,
    ST_HEADER,
    ST_PAYLOAD,
} rx_state_t;

static video_rx_write_cb_t s_writer = NULL;
static uint8_t *s_payload = NULL;
static uint8_t  s_hdr[VPROTO_HEADER_LEN];
static rx_state_t s_state = ST_SYNC;
static int      s_sync_pos = 0;
static int      s_hdr_pos = 0;
static uint32_t s_need = 0;
static uint32_t s_got = 0;
static uint8_t  s_type = 0;
static uint16_t s_w = 0;
static uint16_t s_h = 0;
static uint32_t s_frames = 0;
static uint32_t s_errors = 0;
static bool s_ota_reboot = false;
static SemaphoreHandle_t s_mutex = NULL;

static const uint8_t s_magic[4] = { 'F', 'I', 'S', 'H' };

bool video_rx_init(void)
{
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
    if (s_payload == NULL) {
        s_payload = heap_caps_malloc(VIDEO_MAX_PAYLOAD, MALLOC_CAP_SPIRAM);
    }
    s_state = ST_SYNC;
    s_sync_pos = 0;
    s_hdr_pos = 0;
    s_need = 0;
    s_got = 0;
    return s_payload != NULL;
}

uint32_t video_rx_frames(void) { return s_frames; }
uint32_t video_rx_errors(void) { return s_errors; }

void video_rx_set_writer(video_rx_write_cb_t cb)
{
    s_writer = cb;
}

static void video_rx_feed_inner(const uint8_t *data, size_t len, video_rx_ack_cb_t ack_cb)
{
    if (s_payload == NULL || data == NULL) {
        return;
    }

    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];

        switch (s_state) {
        case ST_SYNC:
            if (b == s_magic[s_sync_pos]) {
                s_hdr[s_sync_pos] = b;
                s_sync_pos++;
                if (s_sync_pos == 4) {
                    s_sync_pos = 0;
                    s_hdr_pos = 4;
                    s_state = ST_HEADER;
                }
            } else {
                s_sync_pos = (b == s_magic[0]) ? 1 : 0;
                if (s_sync_pos == 1) {
                    s_hdr[0] = b;
                }
            }
            break;

        case ST_HEADER:
            s_hdr[s_hdr_pos++] = b;
            if (s_hdr_pos >= VPROTO_HEADER_LEN) {
                vproto_header_t h;
                if (vproto_parse_header(s_hdr, &h) &&
                    h.len > 0 && h.len <= VIDEO_MAX_PAYLOAD) {
                    s_type = h.type;
                    s_w = h.width;
                    s_h = h.height;
                    s_need = h.len;
                    s_got = 0;
                    s_state = ST_PAYLOAD;
                } else {
                    s_errors++;
                    s_state = ST_SYNC;
                    s_sync_pos = 0;
                    s_hdr_pos = 0;
                }
            }
            break;

        case ST_PAYLOAD:
            s_payload[s_got++] = b;
            if (s_got >= s_need) {
                if (s_type == VPROTO_TYPE_JPEG) {
                    if (video_show_jpeg(s_payload, s_need, s_w, s_h)) {
                        s_frames++;
                    } else {
                        s_errors++;
                    }
                } else if (s_type == VPROTO_TYPE_CFG) {
                    printf("cfg frame: len=%u '%.*s'\n", (unsigned)s_need,
                           (int)(s_need < 48 ? s_need : 48), (const char *)s_payload);
                    if (s_need == 4 && memcmp(s_payload, "SCAN", 4) == 0) {
                        /* 扫描 WiFi，把结果文本（FISHAP\n…\n#END）回给 PC */
                        wifi_prov_scan();
                        if (s_writer != NULL) {
                            char *buf = (char *)s_payload;   /* 复用 payload 缓冲（128 KB） */
                            wifi_prov_format_ap_list(buf, 2048);
                            s_writer(buf, strlen(buf));
                        }
                    } else if (s_need == 3 && memcmp(s_payload, "VER", 3) == 0) {
                        /* 查询固件版本 */
                        char vbuf[64];
                        snprintf(vbuf, sizeof(vbuf), "FISHVER " FISH_FW_VERSION "\n#END\n");
                        if (s_writer != NULL) {
                            s_writer(vbuf, strlen(vbuf));
                        }
                    } else if (s_need > 10 && memcmp(s_payload, "OTA_BEGIN ", 10) == 0) {
                        /* 开始 OTA：payload = "OTA_BEGIN <总字节数>" */
                        char tbuf[32];
                        size_t n = s_need - 10;
                        bool ok = false;
                        if (n > sizeof(tbuf) - 1) {
                            n = sizeof(tbuf) - 1;
                        }
                        memcpy(tbuf, s_payload + 10, n);
                        tbuf[n] = '\0';
                        if (n > 0) {
                            ok = fish_ota_begin((uint32_t)strtoul(tbuf, NULL, 10));
                        }
                        const char *r = ok ? "OTAOK\n#END\n" : "OTAERR\n#END\n";
                        if (s_writer != NULL) {
                            s_writer(r, strlen(r));
                        }
                    } else if (s_need == 7 && memcmp(s_payload, "OTA_END", 7) == 0) {
                        /* 结束 OTA：校验并切换启动分区，ACK 后重启 */
                        bool ok = fish_ota_finish();
                        const char *r = ok ? "OTAOK\n#END\n" : "OTAERR\n#END\n";
                        if (s_writer != NULL) {
                            s_writer(r, strlen(r));
                        }
                        if (ok) {
                            s_ota_reboot = true;
                        }
                    } else if (s_need > 6 && memcmp(s_payload, "SPEED ", 6) == 0) {
                        /* 游动速度档位：payload = "SPEED <0..4>" */
                        int lv = -1;
                        char tbuf[16];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n);
                        tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "SPEED %d", &lv) == 1) && fish_legacy_set_speed((uint8_t)lv);
                        const char *r = ok ? "SPEEDOK\n#END\n" : "SPEEDERR\n#END\n";
                        if (s_writer != NULL) {
                            s_writer(r, strlen(r));
                        }
                    } else if (s_need == 4 && memcmp(s_payload, "VIDQ", 4) == 0) {
                        char *obuf = (char *)s_payload;
                        int n = snprintf(obuf, 128, "VID %d %d %u\n#END\n",
                                         video_play_frames(), video_play_fps(),
                                         (unsigned)video_play_size());
                        if (s_writer != NULL) s_writer(obuf, (size_t)n);
                    } else if (s_need > 7 && memcmp(s_payload, "UIMODE ", 7) == 0) {
                        int m = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "UIMODE %d", &m) == 1) && m >= 0 && m <= 2;
                        if (ok) ui_mode_set(m);
                        const char *r = ok ? "UIMODEOK\n#END\n" : "UIMODEERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need == 4 && memcmp(s_payload, "WIFI", 4) == 0) {
                        char *obuf = (char *)s_payload;
                        int n = snprintf(obuf, 128, "WIFI %d %d %s\n#END\n",
                                         (int)wifi_prov_state(), wifi_prov_last_reason(),
                                         wifi_prov_ip());
                        if (s_writer != NULL) s_writer(obuf, (size_t)n);
                    } else if (s_need == 6 && memcmp(s_payload, "ASRGET", 6) == 0) {
                        char *obuf = (char *)s_payload;
                        char cfg[700];
                        asr_format_config(cfg, sizeof(cfg));
                        int n = snprintf(obuf, 1024, "ASR %s\n#END\n", cfg);
                        if (s_writer != NULL) s_writer(obuf, (size_t)n);
                    } else if (s_need > 7 && memcmp(s_payload, "ASRCFG ", 7) == 0) {
                        /* 直接用 payload 缓冲（128 KB）；避免在 USB 任务栈上放 700 字节临时缓冲 */
                        bool ok = false;
                        if (s_need < VIDEO_MAX_PAYLOAD) {
                            s_payload[s_need] = '\0';
                            ok = asr_set_config((const char *)s_payload + 7);
                        }
                        const char *r = ok ? "ASRCFGOK\n#END\n" : "ASRCFGERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 6 && memcmp(s_payload, "ASREN ", 6) == 0) {
                        int en = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "ASREN %d", &en) == 1);
                        if (ok) asr_set_enabled(en != 0);
                        const char *r = ok ? "ASRENOK\n#END\n" : "ASRENERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 4 && memcmp(s_payload, "MIC ", 4) == 0) {
                        int en = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "MIC %d", &en) == 1);
                        if (ok) mic_set_enabled(en != 0);
                        const char *r = ok ? "MICOK\n#END\n" : "MICERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 6 && memcmp(s_payload, "MICTH ", 6) == 0) {
                        float th = 0.0f;
                        char tbuf[20];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "MICTH %f", &th) == 1) && th >= 50.0f;
                        if (ok) mic_set_threshold(th);
                        const char *r = ok ? "MICTHOK\n#END\n" : "MICTHERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need == 7 && memcmp(s_payload, "SENSGET", 7) == 0) {
                        char *obuf = (char *)s_payload;
                        int n = snprintf(obuf, 64, "SENS %d %d\n#END\n",
                                         mic_get_music_sens(), mic_get_voice_sens());
                        if (s_writer != NULL) s_writer(obuf, (size_t)n);
                    } else if (s_need > 8 && memcmp(s_payload, "MUSSENS ", 8) == 0) {
                        int v = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "MUSSENS %d", &v) == 1) && v >= 0 && v <= 100;
                        if (ok) mic_set_music_sens(v);
                        const char *r = ok ? "MUSSENSOK\n#END\n" : "MUSSENSERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 8 && memcmp(s_payload, "ASRSENS ", 8) == 0) {
                        int v = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "ASRSENS %d", &v) == 1) && v >= 0 && v <= 100;
                        if (ok) mic_set_voice_sens(v);
                        const char *r = ok ? "ASRSENSOK\n#END\n" : "ASRSENSERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 5 && memcmp(s_payload, "FORM ", 5) == 0) {
                        int fm = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "FORM %d", &fm) == 1) && fish_legacy_set_form((uint8_t)fm);
                        const char *r = ok ? "FORMOK\n#END\n" : "FORMERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 7 && memcmp(s_payload, "GETSPR ", 7) == 0) {
                        int fs = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        if (sscanf(tbuf, "GETSPR %d", &fs) == 1 && fs >= 0 && fs < 16) {
                            char *sbuf = (char *)s_payload;
                            int slen = fish_legacy_format_sprite((uint8_t)fs, sbuf, 8192);
                            printf("fish: GETSPR slot=%d slen=%d\n", fs, slen);
                            if (slen > 0) {
                                if (s_writer != NULL) s_writer(sbuf, (size_t)slen);
                            } else if (s_writer != NULL) {
                                const char *r = "SPRERR\n#END\n";
                                s_writer(r, strlen(r));
                            }
                        } else if (s_writer != NULL) {
                            const char *r = "SPRERR\n#END\n";
                            s_writer(r, strlen(r));
                        }
                    } else if (s_need > 5 && memcmp(s_payload, "FEED ", 5) == 0) {
                        int k = 0;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "FEED %d", &k) == 1) && fish_legacy_feed((uint8_t)k);
                        const char *r = ok ? "FEEDOK\n#END\n" : "FEEDERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need == 7 && memcmp(s_payload, "STARTLE", 7) == 0) {
                        fish_legacy_startle();
                        if (s_writer != NULL) {
                            const char *r = "STARTLED\n#END\n";
                            s_writer(r, strlen(r));
                        }
                    } else if (s_need > 6 && memcmp(s_payload, "SLEEP ", 6) == 0) {
                        int v = 0;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "SLEEP %d", &v) == 1);
                        if (ok) fish_legacy_set_sleep(v != 0);
                        const char *r = ok ? "SLEEPOK\n#END\n" : "SLEEPERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need > 7 && memcmp(s_payload, "REGION ", 7) == 0) {
                        int rg = -1;
                        char tbuf[12];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n); tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "REGION %d", &rg) == 1) && fish_legacy_set_region((uint8_t)rg);
                        const char *r = ok ? "REGIONOK\n#END\n" : "REGIONERR\n#END\n";
                        if (s_writer != NULL) s_writer(r, strlen(r));
                    } else if (s_need == 8 && memcmp(s_payload, "FISHLIST", 8) == 0) {
                        /* 列出鱼：FISHL\n<slot> <sp> <size> <colour>\n...#END */
                        char *lbuf = (char *)s_payload;   /* 复用 payload 缓冲（128 KB） */
                        if (s_writer != NULL) {
                            fish_legacy_format_list(lbuf, 1024);
                            s_writer(lbuf, strlen(lbuf));
                        }
                    } else if (s_need > 8 && memcmp(s_payload, "FISHDEL ", 8) == 0) {
                        int slot = -1;
                        char tbuf[16];
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n);
                        tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "FISHDEL %d", &slot) == 1) &&
                                  fish_legacy_remove((uint8_t)slot);
                        const char *r = ok ? "FISHDELOK\n#END\n" : "FISHDELERR\n#END\n";
                        if (s_writer != NULL) {
                            s_writer(r, strlen(r));
                        }
                    } else if (s_need > 5 && memcmp(s_payload, "FISH ", 5) == 0) {
                        /* 加鱼：payload = "FISH <species> <size> <colour>" */
                        char tbuf[48];
                        int sp = -1, sz = 1, col = 0;
                        size_t n = s_need < sizeof(tbuf) - 1 ? s_need : sizeof(tbuf) - 1;
                        memcpy(tbuf, s_payload, n);
                        tbuf[n] = '\0';
                        bool ok = (sscanf(tbuf, "FISH %d %d %d", &sp, &sz, &col) == 3) &&
                                  sp >= 0 && sp < 28 &&
                                  fish_legacy_add((uint8_t)sp, (uint8_t)sz, (uint8_t)col);
                        const char *r = ok ? "FISHOK\n#END\n" : "FISHERR\n#END\n";
                        if (s_writer != NULL) {
                            s_writer(r, strlen(r));
                        }
                    } else if (!wifi_prov_handle_cfg(s_payload, s_need)) {
                        /* WiFi 配网文本（SSID=...\nPASS=...） */
                        s_errors++;
                    }
                } else if (s_type == VPROTO_TYPE_CUSTOM) {
                    /* 手绘鱼像素图：[w][h][size][0] + RGB565(LE) */
                    if (s_need > 4) {
                        fish_legacy_upload_sprite(s_payload, s_need);
                    }
                } else if (s_type == VPROTO_TYPE_VIDEO) {
                    /* 视频文件上传：[u32 off][u32 total][data…] → assets 0x8000 之后 */
                    if (s_need >= 8) {
                        uint32_t off = 0, total = 0;
                        memcpy(&off, s_payload, 4);
                        memcpy(&total, s_payload + 4, 4);
                        video_play_upload(off, total, s_payload + 8, s_need - 8);
                    }
                } else if (s_type == VPROTO_TYPE_OTA) {
                    /* OTA 固件分片 */
                    if (!fish_ota_write(s_payload, s_need)) {
                        s_errors++;
                    }
                }
                if (ack_cb != NULL) {
                    ack_cb();
                }
                s_state = ST_SYNC;
                s_sync_pos = 0;
                s_hdr_pos = 0;

                if (s_ota_reboot) {
                    s_ota_reboot = false;
                    vTaskDelay(pdMS_TO_TICKS(200));
                    esp_restart();
                }
            }
            break;

        default:
            s_state = ST_SYNC;
            break;
        }
    }
}

void video_rx_feed(const uint8_t *data, size_t len, video_rx_ack_cb_t ack_cb)
{
    if (s_mutex != NULL) xSemaphoreTake(s_mutex, portMAX_DELAY);
    video_rx_feed_inner(data, len, ack_cb);
    if (s_mutex != NULL) xSemaphoreGive(s_mutex);
}

void video_rx_feed_ex(const uint8_t *data, size_t len, video_rx_ack_cb_t ack_cb,
                      video_rx_write_cb_t writer)
{
    if (s_mutex != NULL) xSemaphoreTake(s_mutex, portMAX_DELAY);
    video_rx_write_cb_t old = s_writer;
    s_writer = writer;
    video_rx_feed_inner(data, len, ack_cb);
    s_writer = old;
    if (s_mutex != NULL) xSemaphoreGive(s_mutex);
}

void video_rx_reset(void)
{
    if (s_mutex != NULL) xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_state = ST_SYNC;
    s_sync_pos = 0;
    s_hdr_pos = 0;
    s_need = 0;
    s_got = 0;
    if (s_mutex != NULL) xSemaphoreGive(s_mutex);
}