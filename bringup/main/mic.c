/*
 * PDM 数字麦克风声控 + 声音分析（MSM261S4030H0 / MP34DT01-M）
 *
 * 硬件（docs/hardware_wiring.md 9.2）：
 *   I2S0 PDM RX：CLK = GPIO38（串 33Ω），DATA = GPIO39，SEL 接 GND（左声道）
 *   采样 16 kHz / 16 bit / 单声道，硬件 PDM→PCM
 *
 * 分析（每块 512 样本 = 32 ms）：
 *   - 去直流（减块均值）后算 RMS / 峰值
 *   - 512 点 FFT → 16 个对数频带柱高（给主画面画频谱）
 *   - 拍手/敲击 = 尖锐脉冲（峰值/RMS 很大）→ fish_legacy_startle()
 *   - 持续有声 1.5 s → 判定为音乐（mic_music_active()），静 0.4 s 后结束
 *   - 长时间安静 45 s → fish_legacy_set_sleep(true)
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "driver/i2s_common.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "mic.h"
#include "fish_legacy.h"
#include "asr.h"
#include "ui_mode.h"

#define MIC_GPIO_CLK      GPIO_NUM_38
#define MIC_GPIO_DIN      GPIO_NUM_39
#define MIC_RATE          16000
#define MIC_BLOCK         512          /* 512 样本 ≈ 32 ms */
#define MIC_THRESH_DEF    900.0f       /* RMS 触发阈值 */
#define MIC_QUIET_SEC     45           /* 无声音多少秒后睡觉 */
#define MIC_COOLDOWN_MS   700          /* 两次受惊的最小间隔 */

#define MIC_REC_MAX_SAMPLES  40000     /* 语音指令最多录 2.5 s */

#define MIC_FFT_N         512
#define MIC_BANDS         MIC_BAND_COUNT

/* 音乐判定 */
#define MUS_ACTIVE_MIN_DB   76.0f      /* 频带 dB 低于这个视为无声（安静 47~69，音乐/说话 76~100） */
#define MUS_SUSTAIN_MS      1500       /* 持续有声多久判为音乐 */
#define MUS_GAP_MS          300        /* 中间停顿超过这个算中断 */
#define MUS_HOLD_MS         800        /* 音乐结束后保持多久 */

/* 拍手/敲击判定 */
#define IMPULSE_CREST       7.0f       /* 峰值/RMS 超过此值算脉冲 */
#define IMPULSE_RMS_FRAC    0.25f      /* 且 RMS >= 阈值 * 0.25 */

static i2s_chan_handle_t s_rx = NULL;
static int16_t *s_rec_buf = NULL;
static volatile bool s_enabled = true;
static volatile float s_thresh = MIC_THRESH_DEF;
static volatile bool s_music = false;
static volatile uint8_t s_bars[MIC_BANDS];
static float s_spec_db[MIC_BANDS];   /* 频谱平滑（频域 3 点 + 时域快升慢降） */
static bool s_spec_inited = false;

/* 灵敏度 0..100（50 默认）—— PC 可调，存 NVS */
static volatile int s_mus_sens = 50;
static volatile int s_asr_sens = 50;

static void sens_save(const char *key, int v)
{
    nvs_handle_t h;
    if (nvs_open("fishtank", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, key, (uint8_t)v);
        nvs_commit(h);
        nvs_close(h);
    }
}

static void sens_load(void)
{
    nvs_handle_t h;
    if (nvs_open("fishtank", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t u = 0;
    size_t len = sizeof(u);
    if (nvs_get_u8(h, "mus_sens", &u) == ESP_OK && u <= 100) {
        s_mus_sens = u;
    }
    len = sizeof(u);
    if (nvs_get_u8(h, "asr_sens", &u) == ESP_OK && u <= 100) {
        s_asr_sens = u;
    }
    nvs_close(h);
    printf("mic: sens mus=%d asr=%d\n", s_mus_sens, s_asr_sens);
}

void mic_set_music_sens(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    s_mus_sens = v;
    sens_save("mus_sens", v);
    printf("mic: music sens=%d\n", v);
}

int mic_get_music_sens(void)
{
    return s_mus_sens;
}

void mic_set_voice_sens(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    s_asr_sens = v;
    sens_save("asr_sens", v);
    printf("mic: voice sens=%d\n", v);
}

int mic_get_voice_sens(void)
{
    return s_asr_sens;
}

static float s_fft_re[MIC_FFT_N];
static float s_fft_im[MIC_FFT_N];
static int s_band_lo[MIC_BANDS];
static int s_band_hi[MIC_BANDS];
static bool s_band_ready = false;

void mic_set_enabled(bool en)
{
    s_enabled = en;
    if (!en) {
        fish_legacy_set_sleep(false);
    }
    printf("mic: enabled=%d\n", en ? 1 : 0);
}

bool mic_enabled(void)
{
    return s_enabled;
}

void mic_set_threshold(float th)
{
    if (th >= 50.0f) {
        s_thresh = th;
        printf("mic: threshold=%.0f\n", th);
    }
}

float mic_threshold(void)
{
    return s_thresh;
}

bool mic_music_active(void)
{
    return s_music;
}

int mic_get_spectrum(uint8_t *bars, int n)
{
    if (bars == NULL || n <= 0) {
        return 0;
    }
    if (n > MIC_BANDS) {
        n = MIC_BANDS;
    }
    for (int i = 0; i < n; i++) {
        bars[i] = s_bars[i];
    }
    return n;
}

static void bands_init(void)
{
    if (s_band_ready) {
        return;
    }
    s_band_ready = true;
    const float f0 = 60.0f, f1 = 7500.0f;
    for (int b = 0; b < MIC_BANDS; b++) {
        const float fa = f0 * powf(f1 / f0, (float)b / (float)MIC_BANDS);
        const float fb = f0 * powf(f1 / f0, (float)(b + 1) / (float)MIC_BANDS);
        int lo = (int)(fa * (float)MIC_FFT_N / (float)MIC_RATE);
        int hi = (int)(fb * (float)MIC_FFT_N / (float)MIC_RATE);
        if (lo < 1) {
            lo = 1;
        }
        if (hi <= lo) {
            hi = lo + 1;
        }
        if (hi > MIC_FFT_N / 2) {
            hi = MIC_FFT_N / 2;
        }
        s_band_lo[b] = lo;
        s_band_hi[b] = hi;
    }
}

static void fft(float *re, float *im, int n)
{
    int j = 0;
    for (int i = 0; i < n; i++) {
        if (i < j) {
            const float tr = re[i]; re[i] = re[j]; re[j] = tr;
            const float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
        int bit = n >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
    }
    for (int len = 2; len <= n; len <<= 1) {
        const float ang = -2.0f * 3.14159265358979f / (float)len;
        const float wr = cosf(ang), wi = sinf(ang);
        const int half = len >> 1;
        for (int i = 0; i < n; i += len) {
            float cr = 1.0f, ci = 0.0f;
            for (int k = 0; k < half; k++) {
                const float ur = re[i + k], ui = im[i + k];
                const float vr = re[i + k + half] * cr - im[i + k + half] * ci;
                const float vi = re[i + k + half] * ci + im[i + k + half] * cr;
                re[i + k] = ur + vr;
                im[i + k] = ui + vi;
                re[i + k + half] = ur - vr;
                im[i + k + half] = ui - vi;
                const float ncr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = ncr;
            }
        }
    }
}

/* 计算本块频谱 → s_bars（0..15）；返回最大频带 dB */
static float spectrum_update(const int16_t *pcm, int n, float mean)
{
    bands_init();
    for (int i = 0; i < MIC_FFT_N; i++) {
        const float w = 0.5f - 0.5f * cosf(2.0f * 3.14159265358979f * (float)i / (float)(MIC_FFT_N - 1));
        s_fft_re[i] = (i < n) ? (((float)pcm[i] - mean) * w) : 0.0f;
        s_fft_im[i] = 0.0f;
    }
    fft(s_fft_re, s_fft_im, MIC_FFT_N);
    float dbv[MIC_BANDS];
    float maxdb = 0.0f;
    for (int b = 0; b < MIC_BANDS; b++) {
        float p = 0.0f;
        for (int k = s_band_lo[b]; k < s_band_hi[b]; k++) {
            p += s_fft_re[k] * s_fft_re[k] + s_fft_im[k] * s_fft_im[k];
        }
        dbv[b] = 10.0f * log10f(p + 1.0f);
        if (dbv[b] > maxdb) {
            maxdb = dbv[b];
        }
    }
    /* 平滑：频域 3 点（左/中/右 = 1:2:1），再时域快升慢降 */
    if (!s_spec_inited) {
        for (int b = 0; b < MIC_BANDS; b++) {
            s_spec_db[b] = dbv[b];
        }
        s_spec_inited = true;
    }
    for (int b = 0; b < MIC_BANDS; b++) {
        const float l = dbv[b > 0 ? b - 1 : 0];
        const float r = dbv[b + 1 < MIC_BANDS ? b + 1 : MIC_BANDS - 1];
        const float d = (l + 2.0f * dbv[b] + r) * 0.25f;
        if (d > s_spec_db[b]) {
            s_spec_db[b] += (d - s_spec_db[b]) * 0.55f;   /* 上升快 */
        } else {
            s_spec_db[b] += (d - s_spec_db[b]) * 0.18f;   /* 下降慢 */
        }
        int bar = (int)((s_spec_db[b] - 62.0f) * 15.0f / 30.0f + 0.5f);
        if (bar < 0) {
            bar = 0;
        }
        if (bar > 15) {
            bar = 15;
        }
        s_bars[b] = (uint8_t)bar;
    }
    return maxdb;
}

static void mic_task(void *arg)
{
    (void)arg;
    int16_t buf[MIC_BLOCK];
    float floor_rms = 50.0f;
    uint32_t last_loud_ms = 0;
    uint32_t last_log_ms = 0;
    uint32_t last_trigger_ms = 0;
    uint32_t sustain_ms = 0, gap_ms = 0, quiet_ms = 0;
    bool rec_active = false;
    int rec_n = 0;
    uint32_t rec_silence_ms = 0;

    for (;;) {
        size_t got = 0;
        esp_err_t err = i2s_channel_read(s_rx, buf, sizeof(buf), &got, 1000);
        if (err != ESP_OK || got < 2) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);

        /* 播放视频 / 截屏 时：音乐频谱和语音声控无效（不触发受惊/录音/睡觉） */
        if (ui_mode_get() != UI_MODE_FISH) {
            rec_active = false;
            s_music = false;
            for (int i = 0; i < MIC_BANDS; i++) {
                s_bars[i] = 0;
            }
            last_loud_ms = now;
            continue;
        }

        const int n = (int)(got / 2);

        /* PDM→PCM 输出带直流偏置：先减去本块均值（DC 去除）再算 RMS/峰值 */
        int32_t sum = 0;
        for (int i = 0; i < n; i++) {
            sum += buf[i];
        }
        const float mean = (float)sum / (float)n;
        float acc = 0.0f;
        float peak = 0.0f;
        for (int i = 0; i < n; i++) {
            const float v = (float)buf[i] - mean;
            acc += v * v;
            const float a = fabsf(v);
            if (a > peak) {
                peak = a;
            }
        }
        const float rms = sqrtf(acc / (float)n);
        const float crest = peak / (rms + 0.001f);
        const float maxdb = spectrum_update(buf, n, mean);

        /* 噪声底：安静时慢慢跟上，变大时几乎不跟 */
        if (rms < floor_rms) {
            floor_rms += (rms - floor_rms) * 0.05f;
        } else {
            floor_rms += (rms - floor_rms) * 0.002f;
        }
        const float trigger = s_thresh > floor_rms * 3.0f ? s_thresh : floor_rms * 3.0f;

        /* 持续有声 → 音乐 */
        const float mus_db = 86.0f - 0.20f * (float)s_mus_sens;      /* 灵敏度 0→86dB，50→76dB，100→66dB */
        float mus_frac = 0.15f - 0.0014f * (float)s_mus_sens;
        if (mus_frac < 0.01f) {
            mus_frac = 0.01f;
        }
        const bool active = (maxdb >= mus_db) || (rms >= mus_frac * s_thresh);
        if (active) {
            sustain_ms += 32;
            gap_ms = 0;
            quiet_ms = 0;
        } else {
            gap_ms += 32;
            if (gap_ms > MUS_GAP_MS) {
                sustain_ms = 0;
            }
            quiet_ms += 32;
        }
        if (!s_music && sustain_ms >= MUS_SUSTAIN_MS) {
            s_music = true;
            printf("mic: music on (maxdb=%.0f rms=%.0f)\n", maxdb, rms);
        }
        if (s_music && quiet_ms >= MUS_HOLD_MS) {
            s_music = false;
            printf("mic: music off\n");
        }

        /* 拍手/敲击：尖锐脉冲（峰值/RMS 很大） */
        const bool impulse = (rms >= s_thresh * IMPULSE_RMS_FRAC) && (crest >= IMPULSE_CREST);
        const bool loud = (rms >= trigger);
        const bool asr_on = asr_enabled();
        if (s_enabled && (impulse || (loud && !s_music && !asr_on)) &&
            (now - last_trigger_ms) > MIC_COOLDOWN_MS) {
            last_trigger_ms = now;
            last_loud_ms = now;
            if (fish_legacy_sleeping()) {
                fish_legacy_set_sleep(false);
            }
            fish_legacy_startle();
            printf("mic: %s rms=%.0f crest=%.1f -> startle\n",
                   impulse ? "impulse" : "loud", rms, crest);
        } else if (s_enabled && rms >= s_thresh * 0.30f) {
            last_loud_ms = now;   /* 一般声音算活动，不睡 */
            if (fish_legacy_sleeping()) {
                fish_legacy_set_sleep(false);
            }
        }

        /* 联网语音识别：录下说话（0.5 s 静音结束，最长 2.5 s）→ 提交到 asr 任务 */
        if (asr_on && s_rec_buf != NULL) {
            float voice_frac = 0.45f - 0.005f * (float)s_asr_sens;   /* 0→0.45，50→0.20，100→0.01 */
            if (voice_frac < 0.01f) {
                voice_frac = 0.01f;
            }
            const bool voice_act = (rms >= s_thresh * voice_frac) && (rms >= floor_rms * 3.0f) && !s_music;
            if (!rec_active && voice_act) {
                rec_active = true;
                rec_n = 0;
                rec_silence_ms = 0;
                printf("mic: rec start rms=%.0f crest=%.1f\n", rms, crest);
            }
            if (rec_active) {
                for (int i = 0; i < n && rec_n < MIC_REC_MAX_SAMPLES; i++) {
                    float v = (float)buf[i] - mean;
                    if (v > 32767.0f) v = 32767.0f;
                    if (v < -32768.0f) v = -32768.0f;
                    s_rec_buf[rec_n++] = (int16_t)v;
                }
                if (voice_act) {
                    rec_silence_ms = 0;
                } else {
                    rec_silence_ms += 32;
                }
                if (rec_silence_ms >= 500 || rec_n >= MIC_REC_MAX_SAMPLES) {
                    if (rec_n >= 1600) {   /* 至少 0.1 s 才提交 */
                        asr_submit(s_rec_buf, rec_n);
                        printf("mic: voice %d samples -> asr\n", rec_n);
                    }
                    rec_active = false;
                }
            }
        } else if (rec_active) {
            rec_active = false;
        }
        /* 长时间安静 → 睡觉 */
        if (s_enabled && !fish_legacy_sleeping() && last_loud_ms != 0 &&
            (now - last_loud_ms) > MIC_QUIET_SEC * 1000u) {
            fish_legacy_set_sleep(true);
            printf("mic: quiet %us -> sleep\n", (unsigned)MIC_QUIET_SEC);
        }

        if (now - last_log_ms >= 2000) {
            last_log_ms = now;
            printf("mic: rms=%u mean=%d floor=%u th=%u crest=%.1f db=%u mus=%d sleeping=%d en=%d\n",
                   (unsigned)rms, (int)mean, (unsigned)floor_rms, (unsigned)trigger,
                   crest, (unsigned)maxdb, s_music ? 1 : 0,
                   fish_legacy_sleeping() ? 1 : 0, s_enabled ? 1 : 0);
        }
    }
}

bool mic_start(void)
{
    if (s_rx != NULL) {
        return true;
    }
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    esp_err_t err = i2s_new_channel(&chan_cfg, NULL, &s_rx);
    if (err != ESP_OK) {
        printf("mic: i2s_new_channel failed (%d)\n", (int)err);
        s_rx = NULL;
        return false;
    }
    i2s_pdm_rx_config_t cfg = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(MIC_RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .clk = MIC_GPIO_CLK,
            .din = MIC_GPIO_DIN,
            .invert_flags = { .clk_inv = false },
        },
    };
    err = i2s_channel_init_pdm_rx_mode(s_rx, &cfg);
    if (err != ESP_OK) {
        printf("mic: init pdm rx failed (%d)\n", (int)err);
        i2s_del_channel(s_rx);
        s_rx = NULL;
        return false;
    }
    err = i2s_channel_enable(s_rx);
    if (err != ESP_OK) {
        printf("mic: enable failed (%d)\n", (int)err);
        i2s_del_channel(s_rx);
        s_rx = NULL;
        return false;
    }
    sens_load();
    if (s_rec_buf == NULL) {
        s_rec_buf = (int16_t *)heap_caps_malloc(MIC_REC_MAX_SAMPLES * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (s_rec_buf == NULL) {
            s_rec_buf = (int16_t *)malloc(MIC_REC_MAX_SAMPLES * 2);
        }
    }
    printf("mic: PDM RX started (clk=%d din=%d rate=%d)\n",
           MIC_GPIO_CLK, MIC_GPIO_DIN, MIC_RATE);
    return xTaskCreate(mic_task, "mic", 6144, NULL, 2, NULL) == pdPASS;
}
