/**
 ****************************************************************************************************
 * @file        myiic.c
 * @brief       板级 I2C 总线统一驱动实现（I2C0 + I2C1）
 ****************************************************************************************************
 */

#include "myiic.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "myiic";

i2c_master_bus_handle_t bus_handle = NULL;          /* I2C0 总线句柄（板载器件） */
i2c_master_bus_handle_t myiic1_bus_handle = NULL;   /* I2C1 总线句柄（触摸 + 外接传感器） */
static SemaphoreHandle_t s_iic1_mutex = NULL;       /* I2C1 共享总线互斥锁 */

/**
 * @brief       初始化板载 I2C0 总线（SDA=IO41, SCL=IO42，幂等）
 * @retval      ESP_OK: 初始化成功；其他: 失败
 */
esp_err_t myiic_init(void)
{
    esp_err_t ret;

    if (bus_handle != NULL)
    {
        return ESP_OK;
    }

    i2c_master_bus_config_t i2c_bus_config = {
        .clk_source                     = I2C_CLK_SRC_DEFAULT,
        .i2c_port                       = IIC_NUM_PORT,
        .scl_io_num                     = IIC_SCL_GPIO_PIN,
        .sda_io_num                     = IIC_SDA_GPIO_PIN,
        .glitch_ignore_cnt              = 7,
        .flags.enable_internal_pullup   = true,
    };

    ret = i2c_new_master_bus(&i2c_bus_config, &bus_handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "create I2C0 bus failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "I2C0 ready (SDA=IO%d, SCL=IO%d)", IIC_SDA_GPIO_PIN, IIC_SCL_GPIO_PIN);
    return ESP_OK;
}

/**
 * @brief       初始化共享 I2C1 总线（SDA=IO39/P1-17, SCL=IO38/P1-18，幂等）
 * @note        GT9xxx 触摸屏与外接传感器（MPU6050 等）共用此总线，各自独立配置速率
 * @retval      ESP_OK: 初始化成功；其他: 失败
 */
esp_err_t myiic1_init(void)
{
    esp_err_t ret;

    if (s_iic1_mutex == NULL)
    {
        s_iic1_mutex = xSemaphoreCreateRecursiveMutex();
    }

    if (myiic1_bus_handle != NULL)
    {
        return ESP_OK;
    }

    i2c_master_bus_config_t i2c1_bus_config = {
        .clk_source                     = I2C_CLK_SRC_DEFAULT,
        .i2c_port                       = IIC1_NUM_PORT,
        .scl_io_num                     = IIC1_SCL_GPIO_PIN,
        .sda_io_num                     = IIC1_SDA_GPIO_PIN,
        .glitch_ignore_cnt              = 7,
        .flags.enable_internal_pullup   = true,
    };

    ret = i2c_new_master_bus(&i2c1_bus_config, &myiic1_bus_handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(TAG, "create I2C1 bus failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(TAG, "I2C1 ready (SDA=IO%d, SCL=IO%d)", IIC1_SDA_GPIO_PIN, IIC1_SCL_GPIO_PIN);
    return ESP_OK;
}

/**
 * @brief       扫描 I2C1 总线上的所有在线器件（7 位地址 0x08~0x77）
 * @retval      ESP_OK: 扫描完成；其他: 总线未初始化
 */
esp_err_t myiic1_scan(void)
{
    uint8_t addr;
    uint8_t found = 0;

    if (myiic1_bus_handle == NULL)
    {
        ESP_LOGE(TAG, "I2C1 bus not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    ESP_LOGI(TAG, "I2C1 scan start (SDA=IO%d, SCL=IO%d)...", IIC1_SDA_GPIO_PIN, IIC1_SCL_GPIO_PIN);

    for (addr = 0x08; addr < 0x78; addr++)
    {
        if (i2c_master_probe(myiic1_bus_handle, addr, 50) == ESP_OK)
        {
            const char *desc = "";
            switch (addr)
            {
                case 0x14:
                case 0x5D: desc = " (GT9xxx Touch)";     break;
                case 0x48: desc = " (TMP117 Temp)";      break;
                case 0x57: desc = " (MAX30102 PPG)";     break;
                case 0x68: desc = " (MPU6050 AD0=GND)";  break;
                case 0x69: desc = " (MPU6050 AD0=3V3)";  break;
                default:   break;
            }
            ESP_LOGI(TAG, "  [I2C1] found 0x%02X%s", addr, desc);
            found++;
        }
    }

    ESP_LOGI(TAG, "I2C1 scan done, found %u device(s)", (unsigned)found);
    return ESP_OK;
}

void myiic1_lock(void)
{
    if (s_iic1_mutex != NULL)
    {
        xSemaphoreTakeRecursive(s_iic1_mutex, portMAX_DELAY);
    }
}

void myiic1_unlock(void)
{
    if (s_iic1_mutex != NULL)
    {
        xSemaphoreGiveRecursive(s_iic1_mutex);
    }
}
