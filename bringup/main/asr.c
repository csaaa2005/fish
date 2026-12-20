/*
 * 联网语音识别（可选；服务商 / 参数由用户自己在 PC app 里选）
 *
 * 供应商 0：OpenAI 兼容 /v1/audio/transcriptions
 *   适用于 OpenAI Whisper API、Groq、硅基流动、自建 whisper.cpp 等
 *   参数：url、key（Bearer）、model、lang
 * 供应商 1：百度短语音识别
 *   参数：key = API Key，secret = Secret Key（token 自动获取并缓存）
 * 公共参数：关键词（默认“喂鱼”）
 *
 * 流程：mic.c 录一段话 → asr_submit() → 本任务 HTTPS 上传 → 解析文字 →
 *       含关键词 → fish_legacy_feed(0)
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_netif_sntp.h"
#include "esp_heap_caps.h"

#include "nvs_flash.h"
#include "nvs.h"
#include "cJSON.h"

#include "asr.h"
#include "fish_legacy.h"
#include "wifi_prov.h"

#define ASR_NVS_NS   "fishtank"

static QueueHandle_t s_q = NULL;
static volatile bool s_enabled = false;
static int s_prov = 0;
static char s_url[256] = "";
static char s_key[192] = "";
static char s_secret[192] = "";
static char s_model[64] = "whisper-1";
static char s_lang[16] = "zh";
#define ASR_MAX_CMD 8
typedef struct {
    char kw[48];
    uint8_t act;    /* 0=喂鱼 1=受惊 2=睡觉 3=醒来 */
} asr_cmd_t;
static asr_cmd_t s_cmds[ASR_MAX_CMD] = { { "喂鱼", 0 } };
static int s_cmd_n = 1;
static bool s_time_tried = false;

typedef struct {
    int16_t *pcm;
    int n;
} asr_job_t;

static void print_hex_line(const char *tag, const char *s, int max);   /* 定义在后面，前面用到 */

static void *bmalloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == NULL) {
        p = malloc(n);
    }
    return p;
}

static int parse_cmd_list(const char *s);
static void format_cmd_list(char *buf, size_t len);

static int parse_cmd_list(const char *s)
{
    s_cmd_n = 0;
    char buf[600];
    snprintf(buf, sizeof(buf), "%s", s);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ";", &save); tok != NULL && s_cmd_n < ASR_MAX_CMD;
         tok = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(tok, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        const char *kw = tok;
        const char *a = eq + 1;
        while (*kw == ' ') kw++;
        while (*a == ' ') a++;
        int act;
        if (strcmp(a, "feed") == 0) act = 0;
        else if (strcmp(a, "startle") == 0) act = 1;
        else if (strcmp(a, "sleep") == 0) act = 2;
        else if (strcmp(a, "wake") == 0) act = 3;
        else continue;
        if (*kw == '\0') {
            continue;
        }
        snprintf(s_cmds[s_cmd_n].kw, sizeof(s_cmds[s_cmd_n].kw), "%s", kw);
        s_cmds[s_cmd_n].act = (uint8_t)act;
        s_cmd_n++;
    }
    return s_cmd_n;
}

static void format_cmd_list(char *buf, size_t len)
{
    static const char *an[] = { "feed", "startle", "sleep", "wake" };
    buf[0] = '\0';
    size_t o = 0;
    for (int i = 0; i < s_cmd_n && o < len; i++) {
        const int n = snprintf(buf + o, len - o, "%s%s=%s", i ? ";" : "",
                               s_cmds[i].kw, an[s_cmds[i].act <= 3 ? s_cmds[i].act : 0]);
        if (n < 0) {
            break;
        }
        o += (size_t)n;
    }
}
/* ---------------- 配置存取 ---------------- */

static void asr_load(void)
{
    nvs_handle_t h;
    if (nvs_open(ASR_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t u = 0;
    size_t len = sizeof(u);
    if (nvs_get_u8(h, "asr_en", &u) == ESP_OK) {
        s_enabled = (u != 0);
    }
    len = sizeof(u);
    if (nvs_get_u8(h, "asr_prov", &u) == ESP_OK) {
        s_prov = (u == 1) ? 1 : 0;
    }
    len = sizeof(s_url);
    nvs_get_str(h, "asr_url", s_url, &len);
    len = sizeof(s_key);
    nvs_get_str(h, "asr_key", s_key, &len);
    len = sizeof(s_secret);
    nvs_get_str(h, "asr_sk", s_secret, &len);
    len = sizeof(s_model);
    nvs_get_str(h, "asr_model", s_model, &len);
    len = sizeof(s_lang);
    nvs_get_str(h, "asr_lang", s_lang, &len);
    {
        char cmds[512] = "";
        len = sizeof(cmds);
        if (nvs_get_str(h, "asr_cmds", cmds, &len) == ESP_OK) {
            parse_cmd_list(cmds);
        }
    }
    nvs_close(h);
}

static void asr_save(void)
{
    nvs_handle_t h;
    if (nvs_open(ASR_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    nvs_set_u8(h, "asr_en", s_enabled ? 1 : 0);
    nvs_set_u8(h, "asr_prov", (uint8_t)s_prov);
    nvs_set_str(h, "asr_url", s_url);
    nvs_set_str(h, "asr_key", s_key);
    nvs_set_str(h, "asr_sk", s_secret);
    nvs_set_str(h, "asr_model", s_model);
    nvs_set_str(h, "asr_lang", s_lang);
    {
        char cmds[512];
        format_cmd_list(cmds, sizeof(cmds));
        nvs_set_str(h, "asr_cmds", cmds);
    }
    nvs_commit(h);
    nvs_close(h);
}

bool asr_enabled(void)
{
    return s_enabled;
}

void asr_set_enabled(bool en)
{
    s_enabled = en;
    nvs_handle_t h;
    if (nvs_open(ASR_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "asr_en", en ? 1 : 0);
        nvs_commit(h);
        nvs_close(h);
    }
    printf("asr: enabled=%d\n", en ? 1 : 0);
}

bool asr_set_config(const char *cfg)
{
    if (cfg == NULL) {
        return false;
    }
    static char tmp[1024];   /* 大缓冲放静态区，别占 USB 任务栈 */
    snprintf(tmp, sizeof(tmp), "%s", cfg);
    char *f[7] = { NULL };
    int k = 0;
    f[k++] = tmp;
    for (char *q = tmp; *q != '\0' && k < 7; q++) {
        if (*q == '|') {
            *q = '\0';
            f[k++] = q + 1;
        }
    }
    if (k < 7) {
        return false;
    }
    s_prov = (atoi(f[0]) == 1) ? 1 : 0;
    snprintf(s_url, sizeof(s_url), "%s", f[1]);
    snprintf(s_key, sizeof(s_key), "%s", f[2]);
    snprintf(s_secret, sizeof(s_secret), "%s", f[3]);
    snprintf(s_model, sizeof(s_model), "%s", f[4]);
    snprintf(s_lang, sizeof(s_lang), "%s", f[5]);
    parse_cmd_list(f[6]);
    asr_save();
    printf("asr: cfg prov=%d url=%s model=%s lang=%s cmds=%s\n",
           s_prov, s_url, s_model, s_lang, f[6]);
    print_hex_line("cmd_hex", f[6], 96);
    return true;
}

void asr_format_config(char *buf, size_t len)
{
    if (buf == NULL || len == 0) {
        return;
    }
    char cmds[512];
    format_cmd_list(cmds, sizeof(cmds));
    snprintf(buf, len, "%d|%d|%s|%s|%s|%s|%s|%s",
             s_enabled ? 1 : 0, s_prov, s_url, s_key, s_secret, s_model, s_lang, cmds);
}

/* ---------------- HTTP ---------------- */

static void time_ensure(void)
{
    if (time(NULL) > 1700000000) {
        return;
    }
    if (!s_time_tried) {
        s_time_tried = true;
        esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("ntp.aliyun.com");
        esp_netif_sntp_init(&cfg);
    }
    for (int i = 0; i < 100; i++) {
        if (time(NULL) > 1700000000) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (time(NULL) <= 1700000000) {
        printf("asr: time not synced\n");
    }
}

typedef struct {
    char *buf;
    int len;
    int cap;
} http_acc_t;

static esp_err_t http_evt(esp_http_client_event_t *evt)
{
    http_acc_t *a = (http_acc_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && a != NULL && evt->data != NULL && evt->data_len > 0) {
        int n = evt->data_len;
        if (a->len + n > a->cap - 1) {
            n = a->cap - 1 - a->len;
        }
        if (n > 0) {
            memcpy(a->buf + a->len, evt->data, (size_t)n);
            a->len += n;
            a->buf[a->len] = '\0';
        }
    }
    return ESP_OK;
}
static int http_do(bool post, const char *url, const char **hdrs, int nhdr,
                   const uint8_t *body, int blen, char *resp, int rcap)
{
    http_acc_t acc = { resp, 0, rcap };
    resp[0] = '\0';
    esp_http_client_config_t cfg = {
        .url = url,
        .method = post ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = 30000,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 2048,
        .buffer_size_tx = 2048,
        .event_handler = http_evt,
        .user_data = &acc,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (h == NULL) {
        return -1;
    }
    for (int i = 0; i < nhdr; i++) {
        const char *c = strchr(hdrs[i], ':');
        if (c != NULL) {
            char name[64];
            size_t nl = (size_t)(c - hdrs[i]);
            if (nl >= sizeof(name)) {
                nl = sizeof(name) - 1;
            }
            memcpy(name, hdrs[i], nl);
            name[nl] = '\0';
            esp_http_client_set_header(h, name, c + 1);
        }
    }
    if (post && body != NULL) {
        esp_http_client_set_post_field(h, (const char *)body, blen);
    }
    /* esp_http_client_perform 会通过 HTTP_EVENT_ON_DATA 把响应体交给事件回调，
     * 必须在回调里累积（之前 perform 之后再 read_response 只能拿到空串）。 */
    esp_err_t err = esp_http_client_perform(h);
    int status = -1;
    if (err == ESP_OK) {
        status = esp_http_client_get_status_code(h);
    } else {
        printf("asr: http err=%d url=%s\n", (int)err, url);
        resp[0] = '\0';
    }
    esp_http_client_cleanup(h);
    return status;
}

static void wav_header(uint8_t *h, uint32_t data_len)
{
    memcpy(h, "RIFF", 4);
    const uint32_t riff = 36 + data_len;
    memcpy(h + 4, &riff, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    const uint32_t fmt = 16;
    memcpy(h + 16, &fmt, 4);
    const uint16_t pcm = 1, ch = 1;
    memcpy(h + 20, &pcm, 2);
    memcpy(h + 22, &ch, 2);
    const uint32_t rate = 16000, byte_rate = 32000;
    memcpy(h + 24, &rate, 4);
    memcpy(h + 28, &byte_rate, 4);
    const uint16_t align = 2, bits = 16;
    memcpy(h + 32, &align, 2);
    memcpy(h + 34, &bits, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data_len, 4);
}

/* ---------------- OpenAI 兼容 ---------------- */

static char *asr_openai(const int16_t *pcm, int n)
{
    const int pcm_bytes = n * 2;
    const int wav_bytes = 44 + pcm_bytes;
    const char *BOUND = "----FishAsrBoundary";
    char head[640];
    const int hn = snprintf(head, sizeof(head),
        "--%s\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"language\"\r\n\r\n%s\r\n"
        "--%s\r\nContent-Disposition: form-data; name=\"file\"; filename=\"fish.wav\"\r\n"
        "Content-Type: audio/wav\r\n\r\n",
        BOUND, s_model, BOUND, s_lang, BOUND);
    char tail[128];
    const int tn = snprintf(tail, sizeof(tail), "\r\n--%s--\r\n", BOUND);
    const int total = hn + wav_bytes + tn;
    uint8_t *body = (uint8_t *)bmalloc((size_t)total);
    char *resp = (char *)bmalloc(8192);
    char *out = NULL;
    if (body == NULL || resp == NULL) {
        free(body);
        free(resp);
        return NULL;
    }
    memcpy(body, head, (size_t)hn);
    wav_header(body + hn, (uint32_t)pcm_bytes);
    memcpy(body + hn + 44, pcm, (size_t)pcm_bytes);
    memcpy(body + hn + wav_bytes, tail, (size_t)tn);

    char ctype[128], auth[256];
    snprintf(ctype, sizeof(ctype), "Content-Type: multipart/form-data; boundary=%s", BOUND);
    snprintf(auth, sizeof(auth), "Authorization: Bearer %s", s_key);
    const char *hdrs[2] = { ctype, auth };
    const char *url = (s_url[0] != '\0') ? s_url : "https://api.openai.com/v1/audio/transcriptions";
    time_ensure();
    const int st = http_do(true, url, hdrs, 2, body, total, resp, 8192);
    if (st == 200) {
        cJSON *root = cJSON_Parse(resp);
        if (root != NULL) {
            const cJSON *t = cJSON_GetObjectItem(root, "text");
            if (cJSON_IsString(t) && t->valuestring != NULL) {
                out = strdup(t->valuestring);
            }
            cJSON_Delete(root);
        }
    } else {
        printf("asr: openai status=%d resp=%.160s\n", st, resp);
    }
    free(body);
    free(resp);
    return out;
}

/* ---------------- 百度短语音 ---------------- */

static char *asr_baidu(const int16_t *pcm, int n)
{
    static char token[200] = "";
    static int64_t token_exp = 0;
    const int64_t now_s = (int64_t)time(NULL);
    char *resp = (char *)bmalloc(8192);
    if (resp == NULL) {
        return NULL;
    }
    if (token[0] == '\0' || now_s > token_exp) {
        char url[512];
        snprintf(url, sizeof(url),
                 "https://aip.baidubce.com/oauth/2.0/token?grant_type=client_credentials&client_id=%s&client_secret=%s",
                 s_key, s_secret);
        time_ensure();
        const int st = http_do(false, url, NULL, 0, NULL, 0, resp, 8192);
        token[0] = '\0';
        if (st == 200) {
            cJSON *root = cJSON_Parse(resp);
            if (root != NULL) {
                const cJSON *t = cJSON_GetObjectItem(root, "access_token");
                const cJSON *e = cJSON_GetObjectItem(root, "expires_in");
                if (cJSON_IsString(t) && t->valuestring != NULL) {
                    snprintf(token, sizeof(token), "%s", t->valuestring);
                    const int64_t ex = (e != NULL && cJSON_IsNumber(e)) ? (int64_t)e->valuedouble : 2592000;
                    token_exp = now_s + ex - 3600;
                }
                cJSON_Delete(root);
            }
        } else {
            printf("asr: baidu token status=%d resp=%.160s\n", st, resp);
        }
        if (token[0] == '\0') {
            printf("asr: baidu token missing resp=%.200s\n", resp);
            free(resp);
            return NULL;
        }
        printf("asr: baidu token ok\n");
    }

    const int pcm_bytes = n * 2;
    const size_t b64cap = ((size_t)pcm_bytes + 2) / 3 * 4 + 8;
    char *b64 = (char *)bmalloc(b64cap);
    if (b64 == NULL) {
        free(resp);
        return NULL;
    }
    {
        static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        const uint8_t *src = (const uint8_t *)pcm;
        size_t o = 0;
        for (int i = 0; i < pcm_bytes; i += 3) {
            const uint32_t a = src[i];
            const uint32_t b = (i + 1 < pcm_bytes) ? src[i + 1] : 0;
            const uint32_t c = (i + 2 < pcm_bytes) ? src[i + 2] : 0;
            const uint32_t v = (a << 16) | (b << 8) | c;
            b64[o++] = T[(v >> 18) & 63];
            b64[o++] = T[(v >> 12) & 63];
            b64[o++] = (i + 1 < pcm_bytes) ? T[(v >> 6) & 63] : '=';
            b64[o++] = (i + 2 < pcm_bytes) ? T[v & 63] : '=';
        }
        b64[o] = '\0';
    }
    const size_t body_cap = b64cap + 1024;
    char *body = (char *)bmalloc(body_cap);
    char *out = NULL;
    if (body != NULL) {
        const int bl = snprintf(body, body_cap,
            "{\"format\":\"pcm\",\"rate\":16000,\"channel\":1,\"cuid\":\"esp32fish\","
            "\"token\":\"%s\",\"speech\":\"%s\",\"len\":%d}",
            token, b64, pcm_bytes);
        const char *hdr = "Content-Type: application/json";
        time_ensure();
        const char *burl = (s_url[0] != '\0') ? s_url : "https://vop.baidu.com/server_api";
        const int st = http_do(true, burl, &hdr, 1,
                               (const uint8_t *)body, bl, resp, 8192);
        if (st == 200) {
            cJSON *root = cJSON_Parse(resp);
            if (root != NULL) {
                const cJSON *r = cJSON_GetObjectItem(root, "result");
                if (cJSON_IsArray(r)) {
                    const cJSON *it = cJSON_GetArrayItem(r, 0);
                    if (cJSON_IsString(it) && it->valuestring != NULL) {
                        out = strdup(it->valuestring);
                    }
                }
                if (out == NULL) {
                    printf("asr: baidu resp=%.160s\n", resp);
                }
                cJSON_Delete(root);
            }
        } else {
            printf("asr: baidu status=%d resp=%.160s\n", st, resp);
        }
        free(body);
    }
    free(b64);
    free(resp);
    return out;
}

static int utf8_len(const char *s)
{
    const unsigned char c = (unsigned char)*s;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

/* 宽松匹配：先严格包含；再按 UTF-8 字符按顺序出现即可（允许中间有空格/标点） */
static bool match_kw(const char *text, const char *kw)
{
    if (strstr(text, kw) != NULL) {
        return true;
    }
    const char *t = text;
    const char *k = kw;
    while (*k != '\0') {
        const int kl = utf8_len(k);
        const char *found = NULL;
        const char *s = t;
        while (*s != '\0') {
            const int sl = utf8_len(s);
            if (sl == kl && memcmp(s, k, (size_t)kl) == 0) {
                found = s + sl;
                break;
            }
            s += sl;
        }
        if (found == NULL) {
            /* 顺序不通 → 再看“关键词每个字符都出现在文本里（顺序任意）”
             * 例：keyword=喂鱼 → “把鱼喂了”“喂一下鱼”“把鱼喂一下”都算命中
             * 只对中文（含非 ASCII 字节）的关键词做，英文词按精确匹配（否则 "feed" 会误中 "defined"） */
            bool has_cjk = false;
            for (const unsigned char *q = (const unsigned char *)kw; *q != '\0'; q++) {
                if (*q >= 0x80) {
                    has_cjk = true;
                    break;
                }
            }
            if (!has_cjk) {
                return false;
            }
            for (const char *q = kw; *q != '\0'; ) {
                const int ql = utf8_len(q);
                bool hit = false;
                for (const char *s = text; *s != '\0'; s += utf8_len(s)) {
                    if (utf8_len(s) == ql && memcmp(s, q, (size_t)ql) == 0) {
                        hit = true;
                        break;
                    }
                }
                if (!hit) {
                    return false;
                }
                q += ql;
            }
            return true;
        }
        t = found;
        k += kl;
    }
    return true;
}

static void print_hex_line(const char *tag, const char *s, int max)
{
    printf("asr: %s=", tag);
    int n = 0;
    if (s != NULL) {
        for (const unsigned char *q = (const unsigned char *)s; *q != '\0' && n < max; q++, n++) {
            printf("%02x", (unsigned)*q);
        }
    }
    printf("\n");
}
/* ---------------- 任务 ---------------- */

static void asr_task(void *arg)
{
    (void)arg;
    asr_job_t job;
    for (;;) {
        if (xQueueReceive(s_q, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (job.pcm == NULL || job.n <= 0) {
            free(job.pcm);
            continue;
        }
        if (!s_enabled) {
            free(job.pcm);
            continue;
        }
        const char *ip = wifi_prov_ip();
        if (ip == NULL || ip[0] == '\0') {
            printf("asr: no wifi\n");
            free(job.pcm);
            continue;
        }
        printf("asr: upload %d samples prov=%d url=%s\n", job.n, s_prov, s_url);
        /* 网络不稳定：最多试 3 次，间隔 0.8s / 1.6s */
        char *text = NULL;
        for (int attempt = 0; attempt < 3 && text == NULL; attempt++) {
            if (attempt > 0) {
                printf("asr: retry %d\n", attempt);
                vTaskDelay(pdMS_TO_TICKS(attempt == 1 ? 800 : 1600));
            }
            text = (s_prov == 1) ? asr_baidu(job.pcm, job.n) : asr_openai(job.pcm, job.n);
        }
        free(job.pcm);
        if (text == NULL) {
            continue;
        }
        printf("asr: '%s'\n", text);
        print_hex_line("text_hex", text, 64);
        for (int i = 0; i < s_cmd_n; i++) {
            if (s_cmds[i].kw[0] != '\0' && match_kw(text, s_cmds[i].kw)) {
                static const char *an[] = { "feed", "startle", "sleep", "wake" };
                printf("asr: match '%s' -> %s\n", s_cmds[i].kw,
                       an[s_cmds[i].act <= 3 ? s_cmds[i].act : 0]);
                switch (s_cmds[i].act) {
                case 0: fish_legacy_feed(0); break;
                case 1: fish_legacy_startle(); break;
                case 2: fish_legacy_set_sleep(true); break;
                case 3: fish_legacy_set_sleep(false); break;
                default: break;
                }
                break;
            }
        }
        free(text);
    }
}

void asr_submit(const int16_t *pcm, int n)
{
    if (!s_enabled || s_q == NULL || pcm == NULL || n <= 0) {
        return;
    }
    int16_t *copy = (int16_t *)bmalloc((size_t)n * 2);
    if (copy == NULL) {
        return;
    }
    memcpy(copy, pcm, (size_t)n * 2);
    asr_job_t job = { copy, n };
    /* 只保留最新一段话：把还没处理/重试中的旧任务丢掉 */
    asr_job_t stale;
    while (xQueueReceive(s_q, &stale, 0) == pdTRUE) {
        free(stale.pcm);
    }
    if (xQueueSend(s_q, &job, 0) != pdTRUE) {
        free(copy);
    }
}

bool asr_start(void)
{
    if (s_q != NULL) {
        return true;
    }
    asr_load();
    s_q = xQueueCreate(4, sizeof(asr_job_t));
    if (s_q == NULL) {
        return false;
    }
    printf("asr: start (en=%d prov=%d url=%s)\n", s_enabled ? 1 : 0, s_prov, s_url);
    return xTaskCreate(asr_task, "asr", 8192, NULL, 2, NULL) == pdPASS;
}
