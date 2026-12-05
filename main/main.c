/**
 ****************************************************************************************************
 * @file        main.c
 * @brief       ESP32-S3 智能健康手环主程序入口
 ****************************************************************************************************
 * @attention
 *
 * 架构分层:
 *   - BSP 驱动层  (components/BSP/):   MYIIC / XL9555 / LED / RGBLCD / TOUCH / MPU6050 / PEDOMETER
 *   - 服务层      (main/service/):     led_service（呼吸灯）, step_service（50Hz 采样与计步）
 *   - 数据桥接层  (main/APP/ui/app_data): 线程安全数据快照，隔离传感器服务与 UI
 *   - 界面应用层  (main/APP/):         lvgl_demo（LVGL 移植）+ APP/ui（6 页面 + 弹窗）
 *
 * 硬件总线分配（以 DNESP32S3 + 4.3 寸 RGB 屏实物为准）:
 *   - I2C0 (SDA=IO41, SCL=IO42): 板载 XL9555(@0x20，控制背光/触摸复位/按键)
 *   - I2C1 (SDA=IO39/P1-17, SCL=IO38/P1-18): 触摸 GT9xxx(@0x14) + 外接 MPU6050(@0x68/0x69)
 *   - LED0 (IO1): LEDC 硬件 PWM + Gamma 校正呼吸灯
 *
 ****************************************************************************************************
 */

#include "esp_err.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "myiic.h"
#include "xl9555.h"
#include "app_data.h"
#include "led_service.h"
#include "step_service.h"
#include "temp_service.h"
#include "lvgl_demo.h"

static const char *TAG = "main";

void app_main(void)
{
    esp_err_t ret;

    /* 1. 初始化 NVS（供后续设置项持久化使用） */
    ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    /* 2. 统一初始化板级总线与 IO 扩展（必须在 LCD/触摸/传感器任务启动之前完成） */
    ESP_ERROR_CHECK(myiic_init());      /* I2C0: 板载总线（IO41/IO42） */
    ESP_ERROR_CHECK(xl9555_init());     /* XL9555 @0x20: LCD 背光、触摸复位、板载按键 */
    ESP_ERROR_CHECK(myiic1_init());     /* I2C1: 共享总线（IO38/IO39 -> 触摸 + MPU6050） */
    myiic1_scan();                      /* 上电扫描 I2C1 在线设备，便于排查接线 */

    /* 3. 初始化线程安全数据桥（隔离底层服务与 LVGL 界面） */
    app_data_init();

    /* 4. 启动后台业务服务 */
    led_service_start();                /* 呼吸灯后台服务（GPIO1 LEDC PWM） */
    step_service_start();               /* 50 Hz MPU6050 + 计步服务 -> 单向写入 app_data */
    temp_service_start();               /* 1 Hz TMP117  + 体温服务 -> 单向写入 app_data */

    /* 5. 启动界面（无屏模式下跳过 RGBLCD/触摸初始化，避免占用 IO4/IO5） */
#if BOARD_HEADLESS_MPU_IO4_IO5
    ESP_LOGI(TAG, "Headless mode (BOARD_HEADLESS_MPU_IO4_IO5=1): I2C1 on IO4(SCL)/IO5(SDA), LCD/LVGL skipped");
#else
    ESP_LOGI(TAG, "SmartHealthBand services started, launching LVGL UI...");
    lvgl_demo();
#endif
}
