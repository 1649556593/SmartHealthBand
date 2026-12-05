/**
 ****************************************************************************************************
 * @file        led_service.c
 * @brief       呼吸灯后台服务实现
 ****************************************************************************************************
 */

#include "led_service.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "led.h"

static const char *TAG = "led_service";

#define LED_BREATHE_UP_MS       1200    /* 渐亮时长（ms） */
#define LED_BREATHE_DOWN_MS     1200    /* 渐暗时长（ms） */
#define LED_BREATHE_PAUSE_MS    300     /* 呼吸间隔（ms） */
#define LED_TASK_STACK          2048
#define LED_TASK_PRIO           2

static TaskHandle_t s_led_task = NULL;

static void led_breathe_task(void *arg)
{
    (void)arg;

    while (1)
    {
        led_fade_to(LED0_BRIGHT_MAX, LED_BREATHE_UP_MS);
        led_fade_to(0, LED_BREATHE_DOWN_MS);
        vTaskDelay(pdMS_TO_TICKS(LED_BREATHE_PAUSE_MS));
    }
}

void led_service_start(void)
{
    if (s_led_task != NULL)
    {
        return;
    }

    led_init();

    if (xTaskCreate(led_breathe_task, "led_breathe", LED_TASK_STACK, NULL, LED_TASK_PRIO, &s_led_task) != pdPASS)
    {
        ESP_LOGE(TAG, "create led_breathe task failed");
        s_led_task = NULL;
    }
}

void led_service_stop(void)
{
    if (s_led_task != NULL)
    {
        vTaskDelete(s_led_task);
        s_led_task = NULL;
    }
    LED0_OFF();
}
