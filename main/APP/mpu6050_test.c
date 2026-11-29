/**
 ****************************************************************************************************
 * @file        mpu6050_test.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.1
 * @date        2026-11-29
 * @brief       MPU6050 学习用测试代码(串口打印数据)
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 学习用代码: 循环扫描 I2C1 -> 发现 0x68 后初始化 -> 每 100ms 打印一次数据
 * 没接线时每 2 秒重扫一次, 可以边插线边看串口, 方便排查接线
 * 接线:VCC->3V3  GND->GND  SCL->IO38(P1 第18脚)  SDA->IO39(P1 第17脚)  AD0->GND
 *
 ****************************************************************************************************
 */

#include <stdio.h>
#include <stdbool.h>
#include "mpu6050_test.h"
#include "mpu6050.h"


#define MPU6050_TEST_PERIOD_MS      100         /* 打印周期: 100ms, 即 10Hz */
#define MPU6050_TEST_RETRY_MS       2000        /* 没扫到设备时的重试周期 */
#define MPU6050_TEST_TASK_STACK     4096        /* 任务栈: printf 浮点需要较大栈 */
#define MPU6050_TEST_TASK_PRIO      3

/**
 * @brief       扫描 I2C1 总线, 打印所有在线设备地址
 * @note        这条总线目前只挂了 MPU6050, 正常应该只看到 0x68;
 *               如果什么都没扫到, 说明接线/供电有问题(P1 第 17、18 脚)
 * @param       无
 * @retval      true:找到了 MPU6050; false:没找到
 */
static bool mpu6050_scan_bus(void)
{
    uint8_t addr;
    bool found = false;

    if (mpu6050_i2c_init() != ESP_OK)
    {
        printf("[mpu6050] i2c1 bus init failed\n");
        return false;
    }

    printf("[mpu6050] I2C1 scan (SCL=IO38, SDA=IO39):\n");

    for (addr = 0x08; addr < 0x78; addr++)
    {
        if (i2c_master_probe(mpu6050_bus_handle, addr, 50) == ESP_OK)
        {
            printf("[mpu6050]   found 0x%02X%s\n", addr, (addr == MPU6050_ADDR) ? "  <-- MPU6050" : "");

            if (addr == MPU6050_ADDR)
            {
                found = true;
            }
        }
    }

    if (!found)
    {
        printf("[mpu6050] 0x68 not found! check: VCC=3V3 / SCL=IO38 / SDA=IO39 / AD0=GND\n");
    }

    return found;
}

/**
 * @brief       MPU6050 测试任务
 * @param       arg: 未使用
 * @retval      无
 */
static void mpu6050_test_task(void *arg)
{
    mpu6050_data_t data = {0};
    bool inited = false;

    (void)arg;

    while (1)
    {
        /* 还没初始化成功: 先扫总线, 扫到了再初始化 */
        if (!inited)
        {
            if (!mpu6050_scan_bus())
            {
                printf("[mpu6050] retry in %d ms ...\n\n", MPU6050_TEST_RETRY_MS);
                vTaskDelay(pdMS_TO_TICKS(MPU6050_TEST_RETRY_MS));
                continue;
            }

            if (mpu6050_init() != ESP_OK)
            {
                printf("[mpu6050] init failed, retry in %d ms ...\n\n", MPU6050_TEST_RETRY_MS);
                vTaskDelay(pdMS_TO_TICKS(MPU6050_TEST_RETRY_MS));
                continue;
            }

            printf("\n[mpu6050]   AX      AY      AZ   |    GX      GY      GZ   |  TEMP\n");
            printf("[mpu6050]  (g)     (g)     (g)   |  (dps)   (dps)   (dps) |  (C)\n");
            inited = true;
            continue;
        }

        if (mpu6050_read(&data) == ESP_OK)
        {
            printf("[mpu6050] %7.3f %7.3f %7.3f | %7.2f %7.2f %7.2f | %5.1f\n",
                   data.acc_x, data.acc_y, data.acc_z,
                   data.gyro_x, data.gyro_y, data.gyro_z,
                   data.temperature);
        }
        else
        {
            ESP_LOGE(mpu6050_tag, "read data failed");
            inited = false;                     /* 中途读失败: 回到扫描状态 */
            continue;
        }

        vTaskDelay(pdMS_TO_TICKS(MPU6050_TEST_PERIOD_MS));
    }
}

/**
 * @brief       启动 MPU6050 测试
 * @note        MPU6050 走独立的 I2C1(IO38/IO39), 不依赖 xl9555_init() 建立的 IIC0
 * @param       无
 * @retval      无
 */
void mpu6050_test_start(void)
{
    BaseType_t ret;

    ret = xTaskCreate(mpu6050_test_task, "mpu6050_test",
                      MPU6050_TEST_TASK_STACK, NULL, MPU6050_TEST_TASK_PRIO, NULL);
    if (ret != pdPASS)
    {
        ESP_LOGE(mpu6050_tag, "create task failed");
    }
}
