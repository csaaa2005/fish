/*
 * 按键菜单（英文，8x16 ASCII）
 *
 * 按键：SET=GPIO4, UP=GPIO5, DN=GPIO6（低电平有效，内部上拉）
 *   - 菜单关闭时：长按 SET 打开菜单
 *   - 菜单内：UP/DN 移动，SET 短按=确认，SET 长按=返回/退出
 *   - Esc？按键没有 Esc，长按 SET 即可
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_mac.h"

#include "lcd.h"
#include "fish_legacy.h"
#include "ui_text.h"
#include "wifi_prov.h"
#include "ui_mode.h"
#include "menu.h"
#include "keys.h"

/* ---------------- 颜色（RGB565） ---------------- */
#define C_BG      0x0000
#define C_FG      0xFFFF
#define C_TITLEBG 0x001F
#define C_DIM     0x8410
#define C_SELFG   0x0000
#define C_SELBG   0xFFFF

/* ---------------- 状态 ---------------- */
enum {
    SCR_NONE = 0,
    SCR_ROOT,
    SCR_WIFI,
    SCR_APLIST,
    SCR_PASS,
    SCR_INFO,
    SCR_MSG,
    SCR_TOAST,
};

/* 主动弹出的提示（如 WiFi 连接结果），几秒后自动消失 */
static char s_toast_text[128];
static uint32_t s_toast_until = 0;
static volatile bool s_toast_pending = false;

static int s_scr = SCR_NONE;
static int s_prev_scr = SCR_ROOT;
static char s_msg[80];
static int s_sel = 0;
static volatile bool s_active = false;

/* AP 列表 */
#define AP_ROWS 8
static int s_ap_sel = 0;
static int s_ap_top = 0;

/* 密码输入 */
static char s_ssid[33];
static char s_pass[65];
static int s_pass_len = 0;
static int s_cand = 0;

static const char CHARSET[] =
    " abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    "!@#$%^&*()-_=+[]{};:'\",.<>/?\\|~`";
#define CHARSET_LEN ((int)sizeof(CHARSET) - 1)
#define CAND_OK     CHARSET_LEN
#define CAND_DEL    (CHARSET_LEN + 1)
#define CAND_NUM    (CHARSET_LEN + 2)

/* ---------------- 按键 ---------------- */
enum { EV_NONE = 0, EV_SHORT, EV_LONG };

typedef struct {
    int pin;
    int raw;
    int stable;
    int cnt;
    uint32_t down_ms;
    bool long_sent;
} key_state_t;

static key_state_t s_keys[3] = {
    { .pin = KEY_UP },
    { .pin = KEY_DN },
    { .pin = KEY_SET },
};

#define KEY_LONG_MS 800
#define KEY_DEBOUNCE_CNT 2

static void keys_ui_init(void)
{
    gpio_config_t io = {
        .pin_bit_mask = (1ULL << KEY_SET) | (1ULL << KEY_UP) | (1ULL << KEY_DN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    /* 启动时已经按住的键（比如上电按住 SET 进调试模式）不产生事件，等松开再按 */
    for (int i = 0; i < 3; i++) {
        int lvl = (gpio_get_level(s_keys[i].pin) == 0) ? 1 : 0;
        s_keys[i].raw = lvl;
        s_keys[i].stable = lvl;
        s_keys[i].cnt = 0;
        s_keys[i].down_ms = 0;
        s_keys[i].long_sent = true;
    }
}

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static int poll_key(int idx, uint32_t now)
{
    key_state_t *k = &s_keys[idx];
    bool raw = (gpio_get_level(k->pin) == 0);   /* 按下 = 低 */

    if ((int)raw != k->raw) {
        k->raw = raw;
        k->cnt = 0;
    } else if (++k->cnt >= KEY_DEBOUNCE_CNT) {
        if ((int)raw != k->stable) {
            k->stable = raw;
            if (raw) {
                k->down_ms = now;
                k->long_sent = false;
            } else if (!k->long_sent) {
                return EV_SHORT;
            }
        }
    }

    if (k->stable && !k->long_sent && (now - k->down_ms) >= KEY_LONG_MS) {
        k->long_sent = true;
        return EV_LONG;
    }
    return EV_NONE;
}

/* ---------------- 小工具 ---------------- */
static void copy_n(char *dst, size_t dst_sz, const char *src, int max_chars)
{
    int i;
    if (dst_sz == 0) {
        return;
    }
    for (i = 0; i < max_chars && i < (int)dst_sz - 1 && src[i] != '\0'; i++) {
        dst[i] = src[i];
    }
    dst[i] = '\0';
}

static void wifi_status_line(char *out, size_t n)
{
    switch (wifi_prov_state()) {
    case WIFI_ST_CONNECTED:
        snprintf(out, n, "WiFi: connected %s", wifi_prov_ip());
        break;
    case WIFI_ST_CONNECTING:
        snprintf(out, n, "WiFi: connecting...");
        break;
    default:
        snprintf(out, n, "WiFi: not connected");
        break;
    }
}

/* ---------------- 绘制 ---------------- */
static void draw_title(uint16_t *fb, const char *title)
{
    ui_fill_rect(fb, 0, 0, UI_W, 22, C_TITLEBG);
    ui_text_draw(fb, 4, 3, title, C_FG, C_TITLEBG);
}

static void draw_item(uint16_t *fb, int y, const char *text, bool selected)
{
    if (selected) {
        ui_fill_rect(fb, 0, y - 2, UI_W, 20, C_SELBG);
        ui_text_draw(fb, 4, y, text, C_SELFG, C_SELBG);
    } else {
        ui_text_draw(fb, 4, y, text, C_FG, C_BG);
    }
}

static void draw_hint(uint16_t *fb, const char *text)
{
    ui_text_draw(fb, 4, 222, text, C_DIM, C_BG);
}

static void draw_root(uint16_t *fb)
{
    char st[64];

    draw_title(fb, "MENU");
    draw_item(fb, 44, "WiFi", s_sel == 0);
    draw_item(fb, 66, "Info", s_sel == 1);

    wifi_status_line(st, sizeof(st));
    ui_text_draw(fb, 4, 104, st, C_DIM, C_BG);

    draw_hint(fb, "SET=enter  hold SET=exit");
}

static void draw_wifi(uint16_t *fb)
{
    char st[64];

    draw_title(fb, "WiFi");
    wifi_status_line(st, sizeof(st));
    ui_text_draw(fb, 4, 26, st, C_DIM, C_BG);

    draw_item(fb, 60, "Scan", s_sel == 0);
    draw_item(fb, 82, "Forget", s_sel == 1);
    draw_item(fb, 104, "Back", s_sel == 2);

    draw_hint(fb, "SET=enter  hold SET=back");
}

static void draw_aplist(uint16_t *fb)
{
    char title[40];
    char line[48];
    char ssid[24];
    int n = wifi_prov_ap_count();
    int total = n + 1;   /* 最后一项是 Back */

    snprintf(title, sizeof(title), "WiFi (%d)", n);
    draw_title(fb, title);

    for (int i = 0; i < AP_ROWS; i++) {
        int idx = s_ap_top + i;
        if (idx >= total) {
            break;
        }
        if (idx == n) {
            draw_item(fb, 32 + i * 20, "< Back", idx == s_ap_sel);
        } else {
            copy_n(ssid, sizeof(ssid), wifi_prov_ap_ssid(idx), 22);
            snprintf(line, sizeof(line), "%-22s %4d", ssid, wifi_prov_ap_rssi(idx));
            draw_item(fb, 32 + i * 20, line, idx == s_ap_sel);
        }
    }

    if (n == 0) {
        ui_text_draw(fb, 4, 64, "No networks found", C_DIM, C_BG);
    }

    draw_hint(fb, "SET=select  hold SET=back");
}

static void draw_pass(uint16_t *fb)
{
    char title[40];
    char buf[40];
    char cand[8];

    copy_n(title, sizeof(title), s_ssid, 28);
    draw_title(fb, title);

    ui_text_draw(fb, 4, 30, "Password:", C_FG, C_BG);

    /* 密码（太长时显示最后 28 个字符） */
    if (s_pass_len <= 28) {
        snprintf(buf, sizeof(buf), "%.28s_", s_pass);
    } else {
        snprintf(buf, sizeof(buf), "..%.26s_", s_pass + s_pass_len - 26);
    }
    ui_text_draw(fb, 4, 52, buf, C_FG, C_BG);

    /* 当前候选字符 */
    if (s_cand == CAND_OK) {
        strcpy(cand, "<OK>");
    } else if (s_cand == CAND_DEL) {
        strcpy(cand, "<DEL>");
    } else {
        cand[0] = '\'';
        cand[1] = CHARSET[s_cand];
        cand[2] = '\'';
        cand[3] = '\0';
    }
    snprintf(buf, sizeof(buf), "Char: %s", cand);
    ui_text_draw(fb, 4, 88, buf, C_FG, C_BG);

    ui_text_draw(fb, 4, 120, "UP/DN change", C_DIM, C_BG);
    ui_text_draw(fb, 4, 140, "SET confirm", C_DIM, C_BG);
    ui_text_draw(fb, 4, 160, "hold SET back", C_DIM, C_BG);
}

static void draw_info(uint16_t *fb)
{
    char buf[48];
    uint8_t mac[6] = {0};

    draw_title(fb, "Info");
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(buf, sizeof(buf), "MAC: %02X:%02X:%02X:%02X:%02X:%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ui_text_draw(fb, 4, 40, buf, C_FG, C_BG);

    if (wifi_prov_state() == WIFI_ST_CONNECTED) {
        snprintf(buf, sizeof(buf), "IP : %s", wifi_prov_ip());
        ui_text_draw(fb, 4, 64, buf, C_FG, C_BG);
    } else {
        ui_text_draw(fb, 4, 64, "IP : -", C_FG, C_BG);
    }

    ui_text_draw(fb, 4, 100, "Fish Display", C_DIM, C_BG);
    draw_hint(fb, "SET=back");
}

static void draw_msg(uint16_t *fb)
{
    draw_title(fb, "Fish");
    ui_text_draw(fb, 4, 100, s_msg, C_FG, C_BG);
    draw_hint(fb, "SET=back");
}

static void draw_toast(uint16_t *fb)
{
    int y = 88;
    char line[40];
    const char *p = s_toast_text;

    draw_title(fb, "Fish");
    while (p != NULL && *p != '\0' && y < 200) {
        const char *nl = strchr(p, '\n');
        int len = (nl != NULL) ? (int)(nl - p) : (int)strlen(p);
        if (len > 29) {
            len = 29;
        }
        memcpy(line, p, len);
        line[len] = '\0';
        ui_text_draw(fb, 4, y, line, C_FG, C_BG);
        y += 20;
        p = (nl != NULL) ? (nl + 1) : NULL;
    }
    draw_hint(fb, "SET=ok");
}

static void menu_draw(void)
{
    uint16_t *fb = lcd_get_buffer();
    if (fb == NULL) {
        return;
    }

    ui_fill_rect(fb, 0, 0, UI_W, UI_H, C_BG);

    switch (s_scr) {
    case SCR_ROOT:   draw_root(fb);   break;
    case SCR_WIFI:   draw_wifi(fb);   break;
    case SCR_APLIST: draw_aplist(fb); break;
    case SCR_PASS:   draw_pass(fb);   break;
    case SCR_INFO:   draw_info(fb);   break;
    case SCR_MSG:    draw_msg(fb);    break;
    case SCR_TOAST:  draw_toast(fb);  break;
    default:         break;
    }

    lcd_flush();
}

static void show_busy(const char *text)
{
    uint16_t *fb = lcd_get_buffer();
    if (fb == NULL) {
        return;
    }
    ui_fill_rect(fb, 0, 0, UI_W, UI_H, C_BG);
    ui_text_draw(fb, 8, 100, text, C_FG, C_BG);
    lcd_flush();
}

static void show_msg(const char *text)
{
    snprintf(s_msg, sizeof(s_msg), "%s", text);
    s_prev_scr = s_scr;
    s_scr = SCR_MSG;
    menu_draw();
}

static void open_menu(void)
{
    s_scr = SCR_ROOT;
    s_sel = 0;
    s_active = true;
    menu_draw();
}

static void close_menu(void)
{
    s_scr = SCR_NONE;
    s_active = false;

    /* 清屏，免得菜单残留在屏幕上 */
    uint16_t *fb = lcd_get_buffer();
    if (fb != NULL) {
        ui_fill_rect(fb, 0, 0, UI_W, UI_H, C_BG);
        lcd_flush();
    }
}

/* ---------------- 菜单任务 ---------------- */

void menu_toast(const char *text, uint32_t ms)
{
    /* 菜单或旧 toast 打开时也要能弹出：
     * 连接中的 toast 会让人 s_active=true 4 秒，随后几秒内到的“连接成功/失败”
     * toast 以前会被 if (s_active) return 吞掉 → 屏幕上永远看不到结果提示。
     * 现在直接覆盖旧 toast（菜单打开也弹，几秒后自动关闭回主画面）。 */
    snprintf(s_toast_text, sizeof(s_toast_text), "%s", (text != NULL) ? text : "");
    s_toast_until = now_ms() + ms;
    s_toast_pending = true;
}

#define MENU_TIMEOUT_MS  15000   /* 菜单无按键 15 秒后自动关闭，回到主画面 */

static void menu_task(void *arg)
{
    (void)arg;
    uint32_t last_redraw = 0;
    uint32_t last_key = 0;

    keys_ui_init();

    for (;;) {
        uint32_t now = now_ms();
        int ev_up = poll_key(0, now);
        int ev_dn = poll_key(1, now);
        int ev_set = poll_key(2, now);
        bool redraw = false;

        if (s_toast_pending) {
            s_toast_pending = false;
            s_scr = SCR_TOAST;
            s_active = true;
            s_sel = 0;
            menu_draw();
        }

        if (ev_up != EV_NONE || ev_dn != EV_NONE || ev_set != EV_NONE) {
            last_key = now;
        }

        if (!s_active) {
            if (ev_set == EV_SHORT) {
                fish_legacy_feed(0);   /* 菜单关闭时：短按 SET（SW）= 喂食 */
            } else if (ev_set == EV_LONG) {
                open_menu();
            } else if (ev_up == EV_SHORT) {
                /* UP（GPIO5）：切换功能 养鱼 → 播放视频 → 截屏 → 养鱼 */
                ui_mode_step(1);
                menu_toast(ui_mode_name(), 1200);
            } else if (ev_dn == EV_SHORT) {
                /* DN（GPIO6）：反向切换 */
                ui_mode_step(-1);
                menu_toast(ui_mode_name(), 1200);
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        /* 菜单超时返回主画面 */
        if ((s_scr != SCR_TOAST) && ((uint32_t)(now - last_key) >= MENU_TIMEOUT_MS)) {
            close_menu();
            continue;
        }

        switch (s_scr) {
        case SCR_ROOT:
            if (ev_set == EV_LONG) { close_menu(); break; }
            if (ev_up == EV_SHORT && s_sel > 0) { s_sel--; redraw = true; }
            if (ev_dn == EV_SHORT && s_sel < 1) { s_sel++; redraw = true; }
            if (ev_set == EV_SHORT) {
                if (s_sel == 0) {
                    s_scr = SCR_WIFI; s_sel = 0; redraw = true;
                } else {
                    s_scr = SCR_INFO; redraw = true;
                }
            }
            break;

        case SCR_WIFI:
            if (ev_set == EV_LONG) { s_scr = SCR_ROOT; s_sel = 0; redraw = true; break; }
            if (ev_up == EV_SHORT && s_sel > 0) { s_sel--; redraw = true; }
            if (ev_dn == EV_SHORT && s_sel < 2) { s_sel++; redraw = true; }
            if (ev_set == EV_SHORT) {
                if (s_sel == 0) {
                    show_busy("Scanning...");
                    wifi_prov_scan();
                    s_ap_sel = 0;
                    s_ap_top = 0;
                    s_scr = SCR_APLIST;
                    redraw = true;
                } else if (s_sel == 1) {
                    wifi_prov_forget();
                    show_msg("Forgotten");
                } else {
                    s_scr = SCR_ROOT; s_sel = 0; redraw = true;
                }
            }
            break;

        case SCR_APLIST: {
            int n = wifi_prov_ap_count();
            int total = n + 1;   /* 最后一项是 Back */
            if (ev_set == EV_LONG) { s_scr = SCR_WIFI; s_sel = 0; redraw = true; break; }
            if (ev_up == EV_SHORT && s_ap_sel > 0) { s_ap_sel--; redraw = true; }
            if (ev_dn == EV_SHORT && s_ap_sel < total - 1) { s_ap_sel++; redraw = true; }

            if (s_ap_sel < s_ap_top) {
                s_ap_top = s_ap_sel;
            }
            if (s_ap_sel >= s_ap_top + AP_ROWS) {
                s_ap_top = s_ap_sel - AP_ROWS + 1;
            }

            if (ev_set == EV_SHORT) {
                if (s_ap_sel >= n) {
                    /* 选中了 Back */
                    s_scr = SCR_WIFI;
                    s_sel = 0;
                    redraw = true;
                } else {
                    copy_n(s_ssid, sizeof(s_ssid), wifi_prov_ap_ssid(s_ap_sel), 32);
                    s_pass_len = 0;
                    s_pass[0] = '\0';
                    s_cand = 0;
                    s_scr = SCR_PASS;
                    redraw = true;
                }
            }
            break;
        }

        case SCR_PASS:
            if (ev_set == EV_LONG) { s_scr = SCR_APLIST; redraw = true; break; }
            if (ev_up == EV_SHORT) { s_cand = (s_cand + 1) % CAND_NUM; redraw = true; }
            if (ev_dn == EV_SHORT) { s_cand = (s_cand + CAND_NUM - 1) % CAND_NUM; redraw = true; }
            if (ev_set == EV_SHORT) {
                if (s_cand == CAND_OK) {
                    wifi_prov_connect(s_ssid, s_pass, true);
                    s_scr = SCR_WIFI;
                    s_sel = 0;
                    redraw = true;
                } else if (s_cand == CAND_DEL) {
                    if (s_pass_len > 0) {
                        s_pass_len--;
                        s_pass[s_pass_len] = '\0';
                    }
                    redraw = true;
                } else if (s_pass_len < (int)sizeof(s_pass) - 1) {
                    s_pass[s_pass_len++] = CHARSET[s_cand];
                    s_pass[s_pass_len] = '\0';
                    s_cand = 0;
                    redraw = true;
                }
            }
            break;

        case SCR_INFO:
            if (ev_set == EV_SHORT || ev_set == EV_LONG) {
                s_scr = SCR_ROOT; s_sel = 0; redraw = true;
            }
            break;

        case SCR_MSG:
            if (ev_set == EV_SHORT || ev_set == EV_LONG) {
                s_scr = s_prev_scr;
                s_sel = 0;
                redraw = true;
            }
            break;

        case SCR_TOAST:
            if ((ev_set == EV_SHORT) || (now >= s_toast_until)) {
                close_menu();
            }
            break;

        default:
            s_scr = SCR_ROOT;
            redraw = true;
            break;
        }

        /* 状态可能变化（连接结果），这些页定时刷新 */
        if (!redraw && (s_scr == SCR_ROOT || s_scr == SCR_WIFI || s_scr == SCR_INFO) &&
            (now - last_redraw) >= 500) {
            redraw = true;
        }
        if (redraw) {
            last_redraw = now;
            menu_draw();
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

bool menu_is_active(void)
{
    return s_active;
}

void menu_start(void)
{
    xTaskCreate(menu_task, "menu", 4096, NULL, 3, NULL);
}
