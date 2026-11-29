/**
 ******************************************************************************
 * @file        main.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2025-01-01
 * @brief       RGBLCD实验
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ******************************************************************************
 * @attention
 * 
 * 实验平台:正点原子 ESP32-S3 开发板
 * 在线视频:www.yuanzige.com
 * 技术论坛:www.openedv.com
 * 公司网址:www.alientek.com
 * 购买地址:openedv.taobao.com
 ******************************************************************************
 */

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include <stdio.h>
#include "lvgl_demo.h"
#include "led.h"
#include "mpu6050_test.h"


/**
 * @brief       程序入口
 * @param       无
 * @retval      无
 */
void app_main(void)
{
    esp_err_t ret;

    ret = nvs_flash_init();     /* 初始化NVS */
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    /* ---------------- LED0: GPIO1, LEDC 硬件 PWM ---------------- */
    led_init();                 /* 配置 LEDC 定时器与通道, 初始全灭 */

    /* 开机指示: 亮起再熄灭各 600ms, 没有屏幕时用来确认 LED 驱动已生效。
     * 不需要这一提示可以删掉下面两行。 */
    led_fade_to(LED0_BRIGHT_MAX, 600);
    led_fade_to(0, 600);

    /* ---------------- MPU6050: I2C1, SCL=IO38 / SDA=IO39 ---------------- */
    /* 独立任务: 先扫描总线, 扫到 0x68 才初始化, 之后每 100ms 打印一次数据。
     * 没接传感器也不会卡住启动, 每 2s 重扫一次, 方便边接线边看串口。 */
    mpu6050_test_start();

    /* ---------------- LVGL 主循环(内部 while(1), 永不返回) ---------------- */
    /* 必须放在最后: 一旦进入就不会再回来 */
    lvgl_demo();
}
