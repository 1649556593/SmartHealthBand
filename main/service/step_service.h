/**
 ****************************************************************************************************
 * @file        step_service.h
 * @brief       运动与计步服务层（50 Hz 采集 MPU6050 -> BSP/PEDOMETER -> 写入 app_data 数据桥）
 ****************************************************************************************************
 * @attention
 *
 *  分层职责:
 *    - 底层驱动: components/BSP/MPU6050（硬件读取） + components/BSP/PEDOMETER（纯 C 算法）
 *    - 本服务层: 50 Hz 定时采样任务、断线自动重连、线程安全快照、单向写入 app_data
 *    - 上层界面: main/APP/ui 只读 app_data 快照，不直接调用传感器或计步服务
 *
 ****************************************************************************************************
 */

#ifndef __STEP_SERVICE_H
#define __STEP_SERVICE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    uint32_t total_steps;       /* 今日累计步数 */
    float    cadence_spm;       /* 步频（步/分钟） */
    uint32_t steps_in_5min;     /* 最近 5 分钟步数 */
    uint16_t active_min;        /* 今日活跃分钟数 */
    bool     valid_activity;    /* 是否构成有效活动（5 分钟内 ≥30 步，供久坐服务消费） */
    bool     sensor_online;     /* MPU6050 当前是否在线 */
} step_service_result_t;

void step_service_start(void);                      /* 启动 50 Hz 计步采集服务（幂等） */
void step_service_stop(void);                       /* 停止计步服务 */
void step_service_reset(void);                      /* 清零步数与活跃统计 */
void step_service_mute(uint32_t duration_ms);       /* 马达震动屏蔽（启动马达前调用） */
void step_service_get(step_service_result_t *out);  /* 线程安全读取最新运动结果快照 */

#ifdef __cplusplus
}
#endif

#endif /* __STEP_SERVICE_H */
