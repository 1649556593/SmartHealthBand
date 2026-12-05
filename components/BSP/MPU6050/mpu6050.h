/**
 ****************************************************************************************************
 * @file        mpu6050.h
 * @brief       MPU6050（GY-521 模块）六轴传感器驱动 —— 头文件
 ****************************************************************************************************
 * @attention
 *
 * 实验平台: 正点原子 DNESP32S3 开发板（带 4.3 寸 RGB 屏）
 * 接线说明:
 *   - 复用 BSP/MYIIC 统一管理的共享总线 I2C1（P1 排针）:
 *       SCL -> IO38 (P1 第 18 脚)
 *       SDA -> IO39 (P1 第 17 脚)
 *       VCC -> 5V（GY-521 板载 3.3V LDO，上拉到内部 3.3V）或 3.3V（若模块无 LDO 必须 3.3V）
 *       GND -> GND
 *       AD0 -> GND（7 位地址 0x68；接 3.3V 时 0x69，驱动自动兼容）
 *   - 为什么不用 37_mpu6050_pedometer 的 IO4/IO5:
 *       本工程接入 RGB 并口屏，IO4=LCD_DE、IO5=LCD_PCLK 已被占用。
 *   - 为什么不用板载 I2C0(IO41/IO42):
 *       IO41/IO42 只连板载器件（XL9555/ES8388 等），未引出到任何排针。
 *
 ****************************************************************************************************
 */

#ifndef __MPU6050_H
#define __MPU6050_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "myiic.h"

#ifdef __cplusplus
extern "C" {
#endif

/* I2C 总线配置: 复用 BSP/MYIIC 的 I2C1（SCL=IO38, SDA=IO39） */
#define MPU6050_I2C_PORT            IIC1_NUM_PORT
#define MPU6050_SCL_GPIO            IIC1_SCL_GPIO_PIN   /* P1 第 18 脚, 丝印 IO38 */
#define MPU6050_SDA_GPIO            IIC1_SDA_GPIO_PIN   /* P1 第 17 脚, 丝印 IO39 */
#define MPU6050_I2C_SPEED           IIC1_SPEED_CLK      /* 与 I2C1 共享总线统一 100kHz */

/* MPU6050 器件地址（AD0 接地 0x68，接 3.3V 0x69） */
#define MPU6050_ADDR                0x68
#define MPU6050_ADDR_ALT            0x69

/* 兼容的器件 ID */
#define MPU6050_ID_MPU6050          0x68                /* MPU6050 / MPU6000 / MPU9150 */
#define MPU6050_ID_MPU6500          0x70                /* MPU6500 / MPU6555 */
#define MPU6050_ID_MPU9250          0x71                /* MPU9250 */

/* 寄存器地址（依据 RM-MPU-6000A 第 4 章） */
#define MPU6050_REG_SMPLRT_DIV      0x19                /* 采样率分频: 1kHz/(1+DIV) */
#define MPU6050_REG_CONFIG          0x1A                /* 配置: DLPF_CFG 位于 bit[2:0] */
#define MPU6050_REG_GYRO_CONFIG     0x1B                /* 陀螺量程: FS_SEL 位于 bit[4:3] */
#define MPU6050_REG_ACCEL_CONFIG    0x1C                /* 加速度量程: AFS_SEL 位于 bit[4:3] */
#define MPU6050_REG_ACCEL_XOUT_H    0x3B                /* 数据起始寄存器（连续 14 字节） */
#define MPU6050_REG_PWR_MGMT_1      0x6B                /* 电源管理 1: 复位/睡眠/时钟源 */
#define MPU6050_REG_PWR_MGMT_2      0x6C                /* 电源管理 2: 六轴待机控制 */
#define MPU6050_REG_WHO_AM_I        0x75                /* 器件 ID */

/* 默认寄存器配置（对应项目开发指南: 50Hz / DLPF=21Hz / ±500°/s / ±4g） */
#define MPU6050_SMPLRT_DIV_50HZ     19                  /* 1000 / (1 + 19) = 50 Hz */
#define MPU6050_DLPF_CFG_21HZ       0x04                /* bit[2:0]=4 -> Acc 21Hz / Gyro 20Hz */
#define MPU6050_GYRO_FS_500DPS      (1 << 3)            /* FS_SEL=1 -> ±500 °/s */
#define MPU6050_ACCEL_FS_4G         (1 << 3)            /* AFS_SEL=1 -> ±4 g */

/* 关键参数 */
#define MPU6050_WHO_AM_I_VAL        0x68
#define MPU6050_I2C_TIMEOUT_MS      200                 /* 有界超时，避免阻塞共享总线 */
#define MPU6050_READ_RETRY          3                   /* 单次读失败重试次数 */
#define MPU6050_ACCEL_LSB_PER_G     8192.0f             /* ±4g 量程对应 8192 LSB/g */
#define MPU6050_GYRO_LSB_PER_DPS    65.5f               /* ±500°/s 量程对应 65.5 LSB/(°/s) */

/* 原始数据（未换算） */
typedef struct
{
    int16_t acc_x;
    int16_t acc_y;
    int16_t acc_z;
    int16_t temperature;
    int16_t gyro_x;
    int16_t gyro_y;
    int16_t gyro_z;
} mpu6050_raw_data_t;

/* 换算后的物理量 */
typedef struct
{
    float acc_x;                                        /* 单位: g */
    float acc_y;
    float acc_z;
    float gyro_x;                                       /* 单位: °/s */
    float gyro_y;
    float gyro_z;
    float temperature;                                  /* 单位: °C */
} mpu6050_data_t;

/* 函数声明 */
esp_err_t mpu6050_i2c_init(void);                               /* 获取/初始化共享 I2C1 总线 */
esp_err_t mpu6050_init(void);                                   /* 初始化 MPU6050（含回读校验） */
esp_err_t mpu6050_read_raw(mpu6050_raw_data_t *raw);            /* 14 字节突发读原始数据 */
esp_err_t mpu6050_read(mpu6050_data_t *data);                   /* 读并换算成物理量 */
uint8_t   mpu6050_get_addr(void);                               /* 当前器件 7 位地址 */

/* 外部可引用的变量 */
extern const char *mpu6050_tag;
extern i2c_master_bus_handle_t mpu6050_bus_handle;
extern i2c_master_dev_handle_t mpu6050_handle;

#ifdef __cplusplus
}
#endif

#endif
