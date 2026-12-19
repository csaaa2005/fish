/*
 * PDM 数字麦克风声控（MSM261S4030H0 / MP34DT01-M）
 *
 * 硬件（docs/hardware_wiring.md 9.2）：
 *   I2S0 PDM RX：CLK = GPIO38（串 33Ω），DATA = GPIO39，SEL 接 GND（左声道）
 *   采样 16 kHz / 16 bit / 单声道，硬件 PDM→PCM
 *
 * 逻辑（上游的受惊/睡觉接口已留好）：
 *   大声（RMS >= 阈值，或噪声底 ×3）→ fish_legacy_startle()；睡觉中会被唤醒
 *   一般声音 → 算“有活动”，不会进入睡觉
 *   持续安静 45 秒 → fish_legacy_set_sleep(true)
 */
#include <math.h>
#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "driver/i2s_common.h"
#include "esp_err.h"
#include "esp_timer.h"

#include "mic.h"
#include "fish_legacy.h"

#define MIC_GPIO_CLK      GPIO_NUM_38
#define MIC_GPIO_DIN      GPIO_NUM_39
#define MIC_RATE          16000
#define MIC_BLOCK         512          /* 512 样本 ≈ 32 ms */
#define MIC_THRESH_DEF    900.0f       /* RMS 触发阈值 */
#define MIC_QUIET_SEC     45           /* 无声音多少秒后睡觉 */
#define MIC_COOLDOWN_MS   700          /* 两次受惊的最小间隔 */

static i2s_chan_handle_t s_rx = NULL;
static volatile bool s_enabled = true;
static volatile float s_thresh = MIC_THRESH_DEF;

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

static void mic_task(void *arg)
{
    (void)arg;
    int16_t buf[MIC_BLOCK];
    float floor_rms = 50.0f;
    uint32_t last_loud_ms = 0;
    uint32_t last_log_ms = 0;
    uint32_t last_trigger_ms = 0;

    for (;;) {
        size_t got = 0;
        esp_err_t err = i2s_channel_read(s_rx, buf, sizeof(buf), &got, 1000);
        if (err != ESP_OK || got < 2) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        const int n = (int)(got / 2);
        /* PDM→PCM 输出带直流偏置：先减去本块均值（DC 去除）再算 RMS，
         * 否则安静的 RMS 会是一个恒定大值（日志里 rms≈1350 就是直流）。 */
        int32_t sum = 0;
        for (int i = 0; i < n; i++) {
            sum += buf[i];
        }
        const float mean = (float)sum / (float)n;
        float acc = 0.0f;
        for (int i = 0; i < n; i++) {
            const float v = (float)buf[i] - mean;
            acc += v * v;
        }
        const float rms = sqrtf(acc / (float)n);
        const uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);

        /* 噪声底：安静时慢慢跟上，变大时几乎不跟 */
        if (rms < floor_rms) {
            floor_rms += (rms - floor_rms) * 0.05f;
        } else {
            floor_rms += (rms - floor_rms) * 0.002f;
        }
        const float trigger = s_thresh > floor_rms * 3.0f ? s_thresh : floor_rms * 3.0f;

        if (s_enabled && rms >= trigger && (now - last_trigger_ms) > MIC_COOLDOWN_MS) {
            last_trigger_ms = now;
            last_loud_ms = now;
            if (fish_legacy_sleeping()) {
                fish_legacy_set_sleep(false);
            }
            fish_legacy_startle();
            printf("mic: sound rms=%.0f floor=%.0f -> startle\n", rms, floor_rms);
        } else if (s_enabled && rms >= s_thresh * 0.30f) {
            last_loud_ms = now;   /* 一般声音算活动，不睡 */
            if (fish_legacy_sleeping()) {
                fish_legacy_set_sleep(false);
            }
        }

        /* 长时间安静 → 睡觉 */
        if (s_enabled && !fish_legacy_sleeping() && last_loud_ms != 0 &&
            (now - last_loud_ms) > MIC_QUIET_SEC * 1000u) {
            fish_legacy_set_sleep(true);
            printf("mic: quiet %us -> sleep\n", (unsigned)MIC_QUIET_SEC);
        }

        if (now - last_log_ms >= 2000) {
            last_log_ms = now;
            printf("mic: rms=%u mean=%d floor=%u th=%u sleeping=%d en=%d\n",
                   (unsigned)rms, (int)mean, (unsigned)floor_rms, (unsigned)trigger,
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
    printf("mic: PDM RX started (clk=%d din=%d rate=%d)\n",
           MIC_GPIO_CLK, MIC_GPIO_DIN, MIC_RATE);
    return xTaskCreate(mic_task, "mic", 4096, NULL, 2, NULL) == pdPASS;
}
