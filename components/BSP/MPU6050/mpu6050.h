/**
 ****************************************************************************************************
 * @file        mpu6050.h
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.1
 * @date        2026-11-29
 * @brief       MPU6050 六轴传感器驱动代码
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 实验平台:正点原子 DNESP32S3 开发板
 * 接线说明:I2C1(排针 P1), SCL=IO38(P1 第 18 脚), SDA=IO39(P1 第 17 脚)
 *           VCC=3V3(VOUT1 排针), GND=GND, AD0=GND(地址 0x68)
 * 为什么不用 IIC0(IO41/42): IO41/IO42 只连板载 XL9555/AP3216C/QMA6100P,
 *                           没有引到排针上, 外部无法接线
 * 注意:GY-521 模块的 IIC 上拉电阻接在 VCC 上, VCC 必须接 3.3V, 接 5V 会损坏 IO
 *
 ****************************************************************************************************
 */

#ifndef __MPU6050_H
#define __MPU6050_H

#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


#ifdef __cplusplus
extern "C" {
#endif

/* IIC 总线配置: 使用 I2C1, 引脚复用触摸屏那条总线(排针上有引出) */
#define MPU6050_I2C_PORT            I2C_NUM_1
#define MPU6050_SCL_GPIO            GPIO_NUM_38     /* P1 第 18 脚, 丝印 IO38 */
#define MPU6050_SDA_GPIO            GPIO_NUM_39     /* P1 第 17 脚, 丝印 IO39 */
#define MPU6050_I2C_SPEED           100000          /* 100kHz: 杜邦线上更稳, 50Hz 采样够用 */

/* MPU6050 器件地址(AD0 接地时为 0x68, 接 3.3V 时为 0x69) */
#define MPU6050_ADDR                0x68

/* 兼容的器件 ID */
#define MPU6050_ID_MPU6050          0x68            /* MPU6050 / MPU6000 / MPU9150 */
#define MPU6050_ID_MPU6500          0x70            /* MPU6500 / MPU6555 */
#define MPU6050_ID_MPU9250          0x71            /* MPU9250 */

/* 寄存器地址 */
#define MPU6050_REG_SMPLRT_DIV      0x19        /* 采样率分频 */
#define MPU6050_REG_CONFIG          0x1A        /* 配置(DLPF) */
#define MPU6050_REG_GYRO_CONFIG     0x1B        /* 陀螺量程 */
#define MPU6050_REG_ACCEL_CONFIG    0x1C        /* 加速度量程 */
#define MPU6050_REG_ACCEL_XOUT_H    0x3B        /* 加速度起始寄存器(连续 14 字节) */
#define MPU6050_REG_PWR_MGMT_1      0x6B        /* 电源管理 1 */
#define MPU6050_REG_PWR_MGMT_2      0x6C        /* 电源管理 2 */
#define MPU6050_REG_WHO_AM_I        0x75        /* 器件 ID */

/* 关键参数 */
#define MPU6050_WHO_AM_I_VAL        0x68        /* MPU6050 的 ID, 兼容芯片见上面 ID 宏 */
#define MPU6050_I2C_TIMEOUT_MS      1000        /* IIC 超时时间, 禁止用 -1 无限等待 */
#define MPU6050_READ_RETRY          3           /* 单次读失败重试次数 */
#define MPU6050_ACCEL_LSB_PER_G     8192.0f     /* ±4g 量程对应 8192 LSB/g */
#define MPU6050_GYRO_LSB_PER_DPS    65.5f       /* ±500°/s 量程对应 65.5 LSB/(°/s) */

/* 原始数据(未换算) */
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
    float acc_x;                                /* 单位: g */
    float acc_y;
    float acc_z;
    float gyro_x;                               /* 单位: °/s */
    float gyro_y;
    float gyro_z;
    float temperature;                          /* 单位: °C */
} mpu6050_data_t;

/* 函数声明 */
esp_err_t mpu6050_i2c_init(void);                               /* 建立 I2C1 总线 */
esp_err_t mpu6050_init(void);                                   /* 初始化 MPU6050 */
esp_err_t mpu6050_read_raw(mpu6050_raw_data_t *raw);            /* 读原始数据 */
esp_err_t mpu6050_read(mpu6050_data_t *data);                   /* 读并换算成物理量 */

/* 外部可引用的变量 */
extern const char *mpu6050_tag;                                 /* 日志 TAG */
extern i2c_master_bus_handle_t mpu6050_bus_handle;              /* I2C1 总线句柄 */
extern i2c_master_dev_handle_t mpu6050_handle;                  /* IIC 设备句柄 */

#ifdef __cplusplus
}
#endif

#endif
