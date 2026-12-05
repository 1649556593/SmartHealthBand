/**
 ****************************************************************************************************
 * @file        led_service.h
 * @brief       呼吸灯后台服务（封装 BSP/LED，以独立低优先级任务运行，不阻塞 UI 与传感器）
 ****************************************************************************************************
 */

#ifndef __LED_SERVICE_H
#define __LED_SERVICE_H

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief  启动呼吸灯服务任务（幂等）
 */
void led_service_start(void);

/**
 * @brief  停止呼吸灯服务任务并熄灭 LED
 */
void led_service_stop(void);

#ifdef __cplusplus
}
#endif

#endif /* __LED_SERVICE_H */
