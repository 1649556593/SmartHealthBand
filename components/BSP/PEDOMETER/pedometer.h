/**
 ******************************************************************************
 * @file        pedometer.h
 * @brief       计步算法（纯 C，不依赖任何 ESP-IDF / FreeRTOS / LVGL 库）
 * @note        完整移植自 37_mpu6050_pedometer/components/BSP/PEDOMETER/pedometer.h
 *
 * 输入：每 20 ms 调用一次 pedometer_update()，传入一帧三轴加速度（单位 g）
 *
 * 处理链：
 *   ① SVM 合加速度            √(ax²+ay²+az²)        消除佩戴方向影响
 *   ② 一阶低通                lp += α(svm − lp)       去高频抖动
 *   ③ 5 s 滑动窗口            增量计算 μ、σ            O(1) 更新
 *   ④ 动态阈值                th = μ + K·σ            自适应不同人/走速
 *   ⑤ 上升沿检测              lp 由下向上穿过 th      找候选步
 *   ⑥ 峰谷对校验              lp − valley > MIN_DIFF  挡手抖/磕碰的假峰
 *   ⑦ 时间窗约束              dt ∈ [250, 2000] ms     挡过密/过疏（停走后自动归零步频）
 *   ⑧ 马达震动屏蔽            now > mute_until        防"设备自己制造运动"
 *
 * 输出：步数、步频、5 分钟滚动步数、"有效活动"判定
 ******************************************************************************
 */

#ifndef __PEDOMETER_H
#define __PEDOMETER_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================ 可调参数 ============================ */

/** 采样率（Hz） */
#define PM_SAMPLE_HZ            50

/** 滑动窗口长度（秒） */
#define PM_WIN_SEC              5

/** 一阶低通系数 α（50 Hz 下 α=0.30 截止约 3.4 Hz） */
#define PM_LP_ALPHA             0.30f

/** 动态阈值系数 K：th = μ + K·σ */
#define PM_K_SIGMA              0.80f

/** 峰谷差门限（g） */
#define PM_MIN_DIFF_G           0.25f

/** 相邻步最小间隔（ms）：步频上限 4 步/秒 */
#define PM_MIN_INTERVAL_MS      250

/** 相邻步最大间隔（ms）：步频下限 0.5 步/秒；超过该时长未迈步时步频自动归零 */
#define PM_MAX_INTERVAL_MS      2000

/** 震动屏蔽的额外余量（ms） */
#define PM_MUTE_MARGIN_MS       300

/** 启动预热时间（ms），消除初始窗口 σ≈0 导致的伪上升沿 */
#define PM_WARMUP_MS            500

/** "有效活动"窗口（秒）与门限（步）：5 分钟内 ≥30 步 */
#define PM_ACT_WIN_SEC          300
#define PM_ACT_NEED_STEPS       30

/* ============================ 数据结构 ============================ */

typedef struct
{
    float    lp;              /* 低通后的 SVM（g）           */
    float    mean;            /* 窗口均值 μ                  */
    float    sigma;           /* 窗口标准差 σ                */
    float    threshold;       /* 当前动态阈值 μ + Kσ         */
    float    valley;          /* 当前谷值（g）               */
    float    last_delta;      /* 最近一次被接受的峰谷差（g） */
    uint32_t steps;           /* 累计步数                    */
    float    cadence_spm;     /* 当前步频（步/分钟）         */
    uint32_t rej_amplitude;   /* 因峰谷差不足被拒次数        */
    uint32_t rej_interval;    /* 因时间窗不符被拒次数        */
    uint32_t rej_mute;        /* 因震动屏蔽被拒次数          */
    uint32_t win_count;       /* 窗口内当前样本数（满 250）  */
} pedometer_debug_t;

/* ============================ 对外接口 ============================ */

void     pedometer_init(uint32_t now_ms);
void     pedometer_reset(uint32_t now_ms);
void     pedometer_update(float ax, float ay, float az, uint32_t now_ms);
void     pedometer_mute(uint32_t now_ms, uint32_t duration_ms);

uint32_t pedometer_steps(void);
float    pedometer_cadence_spm(void);
uint32_t pedometer_steps_in_window(void);
bool     pedometer_is_active(void);
void     pedometer_get_debug(pedometer_debug_t *out);

#ifdef __cplusplus
}
#endif

#endif /* __PEDOMETER_H */
