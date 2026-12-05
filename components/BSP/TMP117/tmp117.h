/**
 ****************************************************************************************************
 * @file        tmp117.h
 * @brief       TMP117 高精度数字温度传感器驱动（I2C，共享 I2C1 总线）
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 器件:    TI TMP117（兼容 TMP116），16 位温度，LSB = 0.0078125 ℃，出厂精度 ±0.1 ℃
 * 接口:    I2C，与触摸 GT9xxx、MPU6050 共用 I2C1（SCL=IO38, SDA=IO39）
 * 地址:    0x48 ~ 0x4B，由模块上的 ADD0 跳线决定（板上丝印 90H/92H/94H/96H）
 *                    90H -> 0x48   92H -> 0x49   94H -> 0x4A   96H -> 0x4B
 * 接线:    VDD->3V3  GND->GND  SCL->IO38  SDA->IO39  ALT->悬空
 *
 * 寄存器（已对照 TI 数据手册 Table 7-3 核对）:
 *   0x00 TEMP_RESULT   温度结果，16 位补码，MSB 在前
 *   0x01 CONFIGURATION 配置：MOD[11:10] / CONV[9:7] / AVG[6:5] / T-nA[4] / POL[3] / DR[2]
 *   0x02 THIGH_LIMIT   高温阈值
 *   0x03 TLOW_LIMIT    低温阈值
 *   0x04 EEPROM_UL     EEPROM 解锁
 *   0x07 TEMP_OFFSET   温度偏移（与温度同格式，直接加到结果上）
 *   0x0F DEVICE_ID     器件 ID：bit[11:0]=0x117（TMP117），bit[15:12]=版本号
 *
 * 注意:
 *   1) 读温度必须按【有符号 int16】解析，用 uint16 会把负温度解析成 500 多度
 *   2) 上电后首次转换完成前，温度寄存器读数是 0x8000（即 -256 ℃），属正常
 *   3) 本驱动只做"读温度"，不启动任何任务；周期采样请放到 service 层
 *
 ****************************************************************************************************
 */

#ifndef __TMP117_H
#define __TMP117_H

#include <stdint.h>
#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================================ 器件参数 ================================ */

/** 默认 7 位地址：ADD0 接 GND（模块跳线 90H 档） */
#define TMP117_ADDR_DEFAULT         0x48

/** 地址扫描范围：ADD0 可接 GND / V+ / SDA / SCL 四种，对应 0x48~0x4B */
#define TMP117_ADDR_MIN             0x48
#define TMP117_ADDR_MAX             0x4B

/** 器件 ID（DEVICE_ID 寄存器 bit[11:0]） */
#define TMP117_DEVICE_ID            0x0117      /* TMP117 */
#define TMP117_DEVICE_ID_116        0x0116      /* TMP116，寄存器兼容 */

/** 1 LSB 对应的摄氏度 */
#define TMP117_LSB_C                0.0078125f

/** 寄存器地址 */
#define TMP117_REG_TEMP             0x00        /* 温度结果 */
#define TMP117_REG_CONFIG           0x01        /* 配置 */
#define TMP117_REG_THIGH            0x02        /* 高温阈值 */
#define TMP117_REG_TLOW             0x03        /* 低温阈值 */
#define TMP117_REG_EEPROM_UL        0x04        /* EEPROM 解锁 */
#define TMP117_REG_TEMP_OFFSET      0x07        /* 温度偏移 */
#define TMP117_REG_DEVICE_ID        0x0F        /* 器件 ID */

/* ---- CONFIGURATION 位定义（对照数据手册 Table 7-6）---- */
#define TMP117_CFG_MOD_SHIFT        10          /* [11:10] 转换模式 */
#define TMP117_CFG_CONV_SHIFT       7           /* [9:7]   转换周期 */
#define TMP117_CFG_AVG_SHIFT        5           /* [6:5]   平均次数 */
#define TMP117_CFG_BIT_TNA          4           /* [4]     报警模式 */
#define TMP117_CFG_BIT_POL          3           /* [3]     报警极性 */
#define TMP117_CFG_BIT_DR           2           /* [2]     报警源 */

#define TMP117_CFG_MASK_CONV        0x0380      /* 0b0000_0011_1000_0000 */
#define TMP117_CFG_MASK_AVG         0x0060      /* 0b0000_0000_0110_0000 */

/* ---- CONV 取值（转换周期，无平均时）---- */
#define TMP117_CONV_15MS            0           /* 15.5 ms */
#define TMP117_CONV_125MS           1
#define TMP117_CONV_250MS           2
#define TMP117_CONV_500MS           3
#define TMP117_CONV_1S              4           /* 默认 */
#define TMP117_CONV_4S              5
#define TMP117_CONV_8S              6
#define TMP117_CONV_16S             7

/* ---- AVG 取值（平均次数）---- */
#define TMP117_AVG_NONE             0           /* 不平均，15.5 ms */
#define TMP117_AVG_8                1           /* 8 次，125 ms */
#define TMP117_AVG_32               2           /* 32 次，500 ms */
#define TMP117_AVG_64               3           /* 64 次，1000 ms */

/**
 * @brief 本驱动使用的配置值
 * @note  MOD=00(连续) + CONV=100(1 s) + AVG=01(8 次平均)
 *        = 0x0220，恰好等于出厂默认值，即使写入失败器件也能正常工作
 *        1 s 周期配合 8 次平均：噪声比单次降低约 2.8 倍，且转换时间 125 ms
 *        远小于 1 s 采样周期，不会拖慢响应
 *        想更稳可把 AVG 改成 TMP117_AVG_32（0x0240，噪声再降一半）
 */
#define TMP117_CONFIG_VALUE         ((0u << TMP117_CFG_MOD_SHIFT) |          \
                                     (TMP117_CONV_1S << TMP117_CFG_CONV_SHIFT) | \
                                     (TMP117_AVG_8 << TMP117_CFG_AVG_SHIFT))

/* ================================ 运行参数 ================================ */

/** I2C 单次传输超时（ms），禁止用 -1 无限等待 */
#define TMP117_I2C_TIMEOUT_MS       100

/** 读寄存器失败重试次数 */
#define TMP117_READ_RETRY           3

/* ================================ 对外接口 ================================ */

/**
 * @brief  初始化 TMP117（幂等）
 * @note   内部流程：建立/复用 I2C1 共享总线 -> 扫描 0x48~0x4B 找器件
 *         -> 读 DEVICE_ID 校验 -> 写 CONFIG -> 回读校验
 * @retval ESP_OK 成功；ESP_ERR_NOT_FOUND 没找到；其它为 I2C 错误
 */
esp_err_t tmp117_init(void);

/** @brief 器件是否已初始化成功 */
bool tmp117_is_online(void);

/** @brief 实际响应的 7 位地址（0x48~0x4B） */
uint8_t tmp117_get_addr(void);

/** @brief DEVICE_ID（bit[11:0]，0x0117 表示 TMP117） */
uint16_t tmp117_get_device_id(void);

/**
 * @brief  读原始温度值
 * @param  raw 输出：16 位补码，1 LSB = 0.0078125 ℃
 * @retval ESP_OK 成功
 */
esp_err_t tmp117_read_raw(int16_t *raw);

/**
 * @brief  读温度，换算成 0.1 ℃ 为单位的整数（给 app_data 用）
 * @param  temp_x10 输出：365 表示 36.5 ℃
 * @note   与 app_data_set_body_temp() 的单位完全一致，可直接传入
 */
esp_err_t tmp117_read_x10(int16_t *temp_x10);

/**
 * @brief  读温度，换算成摄氏度浮点
 */
esp_err_t tmp117_read_celsius(float *celsius);

/**
 * @brief  读配置寄存器原始值（调试用）
 */
esp_err_t tmp117_read_config(uint16_t *config);

/**
 * @brief  写硬件温度偏移（TEMP_OFFSET 寄存器 0x07）
 * @param  offset_c 偏移量，单位 ℃，范围 -256 ~ +255.99
 * @note   偏移会由芯片直接加到温度结果上，读出来即为补偿后的值
 *         精度 0.0078125 ℃，写 3.8 实际存 3.796875 ℃
 *         如果软件层也在做补偿，务必只选一处，否则会叠加两次
 */
esp_err_t tmp117_set_hw_offset(float offset_c);

/**
 * @brief  打印关键寄存器表（上电自检时调用）
 */
void tmp117_dump(void);

/**
 * @brief  扫描 I2C1 上的 0x48~0x4B，打印哪些档位有器件（排查跳线用）
 * @retval 找到的地址，0 表示没找到
 */
uint8_t tmp117_scan(void);

#ifdef __cplusplus
}
#endif

#endif /* __TMP117_H */
