/**
 ******************************************************************************
 * @file        pedometer.c
 * @brief       计步算法实现（纯 C，无 ESP-IDF 依赖）
 * @note        完整移植自 37_mpu6050_pedometer/components/BSP/PEDOMETER/pedometer.c，
 *              并补充停走超过 PM_MAX_INTERVAL_MS 时步频自动归零的逻辑。
 ******************************************************************************
 */

#include <math.h>
#include <string.h>

#include "pedometer.h"

/* ============================ 内部宏 ============================ */

#define WIN_SIZE        (PM_SAMPLE_HZ * PM_WIN_SEC)     /* 250 */
#define ACT_RING_SIZE   (PM_ACT_WIN_SEC)                /* 300 */
#define NO_PREV_STEP    0xFFFFFFFFu

/* ============================ 内部变量 ============================ */

static float    s_lp            = 1.0f;
static float    s_win[WIN_SIZE];
static int      s_win_idx       = 0;
static int      s_win_cnt       = 0;
static float    s_win_sum       = 0.0f;
static float    s_win_sq        = 0.0f;

static bool     s_above         = false;
static float    s_valley        = 1.0f;
static float    s_last_delta    = 0.0f;

static uint32_t s_steps         = 0;
static uint32_t s_last_step_ms  = NO_PREV_STEP;
static float    s_cadence_spm   = 0.0f;

static uint32_t s_mute_until_ms = 0;
static uint32_t s_init_ms       = 0;

static uint32_t s_act_ring[ACT_RING_SIZE];
static int      s_act_idx       = 0;
static int      s_act_cnt       = 0;
static uint32_t s_act_last_sec  = 0;

static uint32_t s_rej_amp       = 0;
static uint32_t s_rej_itv       = 0;
static uint32_t s_rej_mute      = 0;

/* ============================ 内部函数 ============================ */

static void window_push(float v)
{
    if (s_win_cnt == WIN_SIZE)
    {
        float old = s_win[s_win_idx];
        s_win_sum -= old;
        s_win_sq  -= old * old;
    }
    else
    {
        s_win_cnt++;
    }

    s_win[s_win_idx] = v;
    s_win_sum += v;
    s_win_sq  += v * v;
    s_win_idx  = (s_win_idx + 1) % WIN_SIZE;
}

static void window_stats(float *mean, float *sigma)
{
    if (s_win_cnt == 0)
    {
        *mean  = 1.0f;
        *sigma = 0.0f;
        return;
    }

    float m   = s_win_sum / (float)s_win_cnt;
    float var = s_win_sq / (float)s_win_cnt - m * m;

    if (var < 0.0f)
    {
        var = 0.0f;
    }

    *mean  = m;
    *sigma = sqrtf(var);
}

static void activity_tick(uint32_t now_ms)
{
    uint32_t sec = now_ms / 1000u;

    if (sec != s_act_last_sec)
    {
        s_act_last_sec = sec;
        s_act_ring[s_act_idx] = s_steps;
        s_act_idx = (s_act_idx + 1) % ACT_RING_SIZE;
        if (s_act_cnt < ACT_RING_SIZE)
        {
            s_act_cnt++;
        }
    }
}

/* ============================ 对外接口 ============================ */

void pedometer_init(uint32_t now_ms)
{
    s_lp         = 1.0f;
    s_above      = false;
    s_valley     = 1.0f;
    s_last_delta = 0.0f;

    s_steps        = 0;
    s_last_step_ms = NO_PREV_STEP;
    s_cadence_spm  = 0.0f;

    s_mute_until_ms = 0;
    s_init_ms       = now_ms;

    s_act_idx      = 0;
    s_act_cnt      = 0;
    s_act_last_sec = now_ms / 1000u;
    memset(s_act_ring, 0, sizeof(s_act_ring));

    s_rej_amp  = 0;
    s_rej_itv  = 0;
    s_rej_mute = 0;

    s_win_idx = 0;
    s_win_cnt = 0;
    s_win_sum = 0.0f;
    s_win_sq  = 0.0f;
}

void pedometer_reset(uint32_t now_ms)
{
    uint32_t mute = s_mute_until_ms;
    pedometer_init(now_ms);
    s_mute_until_ms = mute;
}

void pedometer_mute(uint32_t now_ms, uint32_t duration_ms)
{
    s_mute_until_ms = now_ms + duration_ms + PM_MUTE_MARGIN_MS;
}

void pedometer_update(float ax, float ay, float az, uint32_t now_ms)
{
    /* ① SVM 合加速度 */
    float svm = sqrtf(ax * ax + ay * ay + az * az);

    /* ② 一阶低通 */
    s_lp += PM_LP_ALPHA * (svm - s_lp);

    /* ③ 滑动窗口统计 */
    window_push(s_lp);

    float mean, sigma;
    window_stats(&mean, &sigma);

    /* ④ 动态阈值 */
    float threshold = mean + PM_K_SIGMA * sigma;

    /* ⑤ 上升沿检测 */
    bool now_above = (s_lp > threshold);
    bool rising    = now_above && (!s_above);
    s_above = now_above;

    /* 谷值跟踪 */
    if (!now_above)
    {
        if (s_lp < s_valley)
        {
            s_valley = s_lp;
        }
    }

    /* ⑥⑦⑧ 三重校验 */
    if (rising)
    {
        float    delta = s_lp - s_valley;
        uint32_t dt    = (s_last_step_ms == NO_PREV_STEP)
                         ? NO_PREV_STEP
                         : (now_ms - s_last_step_ms);

        if ((now_ms - s_init_ms) < PM_WARMUP_MS)
        {
            /* 预热期内仅更新窗口和谷值 */
        }
        else if (now_ms < s_mute_until_ms)
        {
            s_rej_mute++;
        }
        else if (delta <= PM_MIN_DIFF_G)
        {
            s_rej_amp++;
        }
        else if ((dt != NO_PREV_STEP) && (dt <= PM_MIN_INTERVAL_MS))
        {
            s_rej_itv++;
        }
        else
        {
            /* 间隔 > MAX 也计步（支持走走停停），但该次步频不可信置 0 */
            s_steps++;
            s_last_step_ms = now_ms;
            s_last_delta   = delta;

            if ((dt != NO_PREV_STEP) && (dt < PM_MAX_INTERVAL_MS))
            {
                s_cadence_spm = 60000.0f / (float)dt;
            }
            else
            {
                s_cadence_spm = 0.0f;
            }
        }

        s_valley = s_lp;
    }

    /* 停走超时后步频自动衰减归零，避免界面一直停留在旧步频 */
    if ((s_last_step_ms != NO_PREV_STEP) &&
        ((now_ms - s_last_step_ms) >= PM_MAX_INTERVAL_MS))
    {
        s_cadence_spm = 0.0f;
    }

    activity_tick(now_ms);
}

uint32_t pedometer_steps(void)
{
    return s_steps;
}

float pedometer_cadence_spm(void)
{
    return s_cadence_spm;
}

uint32_t pedometer_steps_in_window(void)
{
    if (s_act_cnt == 0)
    {
        return 0;
    }

    int oldest_idx = (s_act_idx - s_act_cnt + ACT_RING_SIZE * 2) % ACT_RING_SIZE;
    uint32_t oldest = s_act_ring[oldest_idx];

    return (s_steps >= oldest) ? (s_steps - oldest) : 0;
}

bool pedometer_is_active(void)
{
    return pedometer_steps_in_window() >= PM_ACT_NEED_STEPS;
}

void pedometer_get_debug(pedometer_debug_t *out)
{
    if (out == NULL)
    {
        return;
    }

    float mean, sigma;
    window_stats(&mean, &sigma);

    out->lp            = s_lp;
    out->mean          = mean;
    out->sigma         = sigma;
    out->threshold     = mean + PM_K_SIGMA * sigma;
    out->valley        = s_valley;
    out->last_delta    = s_last_delta;
    out->steps         = s_steps;
    out->cadence_spm   = s_cadence_spm;
    out->rej_amplitude = s_rej_amp;
    out->rej_interval  = s_rej_itv;
    out->rej_mute      = s_rej_mute;
    out->win_count     = (uint32_t)s_win_cnt;
}
