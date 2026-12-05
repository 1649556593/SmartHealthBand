/**
 ****************************************************************************************************
 * @file        temp_service.h
 * @brief       体温服务层（1 Hz 采集 TMP117 -> 滤波 -> 校准 -> 写入 app_data 数据桥）
 ****************************************************************************************************
 * @attention
 *
 *  分层职责:
 *    - 底层驱动: components/BSP/TMP117（只读原始温度）
 *    - 本服务层: 1 Hz 定时采样、有效性判别、滤波、皮肤->腋温校准、断线重连、单向写入 app_data
 *    - 上层界面: main/APP/ui 只读 app_data 快照，不直接调用传感器
 *
 *  测量的是【手腕皮肤温度】，经固定偏移校准到腋温量级。
 *  仅用于趋势参考，不作医学诊断。
 *
 ****************************************************************************************************
 */

#ifndef __TEMP_SERVICE_H
#define __TEMP_SERVICE_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ================================ 可调参数 ================================ */

/** 采样周期（ms）。体温是慢变量，1 Hz 足够 */
#define TEMP_SERVICE_PERIOD_MS          1000

/**
 * @brief 皮肤温度 -> 腋温的校准偏移（单位 0.1 ℃）
 * @note  文献典型值：腕部皮温约 32.5~33.0 ℃，腋温约 36.5 ℃，差值 3.5~4.0 ℃。
 *        这里取 +3.8 ℃。个体差异可达 ±0.5 ℃，如需精确请改用实测标定值。
 *        运行时可用 temp_service_set_offset_x10() 覆盖。
 */
#define TEMP_SERVICE_OFFSET_X10_DEFAULT 38      /* +3.8 ℃ */

/** 有效温度范围（0.1 ℃）：手腕皮温的物理可能区间，用来挡掉通信坏帧 */
#define TEMP_SERVICE_VALID_MIN_X10      200     /* 20.0 ℃ */
#define TEMP_SERVICE_VALID_MAX_X10      420     /* 42.0 ℃ */

/** 变化率上限（0.1 ℃/秒）：人体皮温不可能比这更快 */
#define TEMP_SERVICE_RATE_MAX_X10_S     10      /* 1.0 ℃/s */

/** 一阶低通系数：1 Hz 采样下时间常数约 4 秒 */
#define TEMP_SERVICE_EMA_ALPHA          0.20f

/** 传感器离线时的重连间隔（ms） */
#define TEMP_SERVICE_RETRY_MS           5000

/** 任务栈与优先级 */
#define TEMP_SERVICE_TASK_STACK         4096
#define TEMP_SERVICE_TASK_PRIO          3

/* ================================ 数据结构 ================================ */

/** 服务内部状态快照（调试/答辩用，界面不依赖它） */
typedef struct
{
    int16_t  temp_x10;          /* 校准后、滤波后的温度（×10，365 = 36.5 ℃） */
    int16_t  skin_x10;          /* 校准前的皮肤温度（×10） */
    int16_t  raw_x10;           /* 最近一次原始读数（×10），未滤波 */
    bool     valid;             /* 当前读数是否可信 */
    bool     sensor_online;     /* TMP117 是否在线 */
    int16_t  offset_x10;        /* 当前校准偏移（×10） */
    uint32_t ok_cnt;            /* 累计有效帧 */
    uint32_t reject_range;      /* 因超范围被拒 */
    uint32_t reject_rate;       /* 因变化率超限被拒 */
    uint32_t reject_comm;       /* 因通信失败被拒 */
    uint32_t retry_cnt;         /* 离线重连次数 */
} temp_service_result_t;

/* ================================ 对外接口 ================================ */

/** @brief 启动体温服务（幂等，重复调用无副作用） */
void temp_service_start(void);

/** @brief 停止体温服务 */
void temp_service_stop(void);

/**
 * @brief  线程安全读取服务状态快照
 * @param  out 输出结构体，可为 NULL 之外的任意指针
 */
void temp_service_get(temp_service_result_t *out);

/**
 * @brief  设置校准偏移
 * @param  offset_x10 偏移量（×10），38 表示 +3.8 ℃
 * @note   只影响内存值，掉电恢复默认；如需持久化请自行存 NVS
 */
void temp_service_set_offset_x10(int16_t offset_x10);

/** @brief 读取当前校准偏移（×10） */
int16_t temp_service_get_offset_x10(void);

/** @brief TMP117 是否在线 */
bool temp_service_online(void);

#ifdef __cplusplus
}
#endif

#endif /* __TEMP_SERVICE_H */
