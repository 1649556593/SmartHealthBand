/**
 ****************************************************************************************************
 * @file        myiic.h
 * @brief       板级 I2C 总线统一驱动（I2C0 板载总线 + I2C1 触摸/外接传感器总线）
 ****************************************************************************************************
 * @attention
 *
 * 实验平台: 正点原子 DNESP32S3 开发板
 * 总线划分:
 *   - I2C0 (板载总线): SDA=GPIO41, SCL=GPIO42, 400kHz -> XL9555(0x20) / 板载器件（未引出到排针）
 *   - I2C1 (共享总线): SDA=GPIO39(P1-17), SCL=GPIO38(P1-18) -> GT9xxx触摸(0x14) + 外接传感器(MPU6050等)
 *
 * 规范说明:
 *   两条总线均由本模块统一创建与管理，支持幂等调用，禁止各器件驱动各自重复创建同一端口总线。
 *
 ****************************************************************************************************
 */

#ifndef __MYIIC_H
#define __MYIIC_H

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_log.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 模式开关（一处切换，无需四处改代码） ----------------
 * 1 = 无屏模式: 关闭 RGBLCD 与触摸屏，I2C1 使用 P1-1(IO4=SCL) / P1-2(IO5=SDA)
 * 0 = 完整模式: 开启 RGBLCD 与触摸屏，I2C1 使用 P1-18(IO38=SCL) / P1-17(IO39=SDA)
 */
#define BOARD_HEADLESS_MPU_IO4_IO5  0

/* ---------------- I2C0: 板载总线（XL9555 等） ---------------- */
#define IIC_NUM_PORT            I2C_NUM_0       /* IIC0 */
#define IIC_SPEED_CLK           400000          /* 速率 400kHz */
#define IIC_SDA_GPIO_PIN        GPIO_NUM_41     /* IIC0_SDA 引脚 */
#define IIC_SCL_GPIO_PIN        GPIO_NUM_42     /* IIC0_SCL 引脚 */

/* ---------------- I2C1: 外接传感器总线（完整模式下与触摸屏共享） ---------------- */
#define IIC1_NUM_PORT           I2C_NUM_1       /* IIC1 */
#define IIC1_SPEED_CLK          100000          /* 统一 100kHz：兼容面包板长线，避免触摸(400k)与传感器(100k)来回切速导致总线毛刺 */
#if BOARD_HEADLESS_MPU_IO4_IO5
    #define IIC1_SCL_GPIO_PIN   GPIO_NUM_4      /* P1 第 1 脚，丝印 IO4（与 37_mpu6050 一致） */
    #define IIC1_SDA_GPIO_PIN   GPIO_NUM_5      /* P1 第 2 脚，丝印 IO5（与 37_mpu6050 一致） */
#else
    #define IIC1_SCL_GPIO_PIN   GPIO_NUM_38     /* P1 第 18 脚，丝印 IO38 */
    #define IIC1_SDA_GPIO_PIN   GPIO_NUM_39     /* P1 第 17 脚，丝印 IO39 */
#endif

extern i2c_master_bus_handle_t bus_handle;          /* I2C0 总线句柄 */
extern i2c_master_bus_handle_t myiic1_bus_handle;   /* I2C1 总线句柄 */

/* 函数声明 */
esp_err_t myiic_init(void);     /* 初始化 I2C0（幂等） */
esp_err_t myiic1_init(void);    /* 初始化 I2C1（幂等，触摸与外接传感器共用） */
esp_err_t myiic1_scan(void);    /* 扫描 I2C1 总线上的在线器件并打印 */
void      myiic1_lock(void);    /* 获取 I2C1 共享总线互斥锁 */
void      myiic1_unlock(void);  /* 释放 I2C1 共享总线互斥锁 */

#ifdef __cplusplus
}
#endif

#endif
