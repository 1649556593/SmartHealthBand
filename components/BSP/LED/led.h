/**
 ****************************************************************************************************
 * @file        led.h
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.2
 * @date        2025-01-01
 * @brief       LED驱动代码（LEDC-PWM 调光 + Gamma 校正版）
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 实验平台:正点原子 ESP32-S3 开发板
 * 在线视频:www.yuanzige.com
 * 技术论坛:www.openedv.com
 * 公司网址:www.alientek.com
 * 购买地址:openedv.taobao.com
 *
 * 修改说明：
 *   1. 由 GPIO 电平控制改为 LEDC 硬件 PWM 控制，从而支持亮度调节。
 *   2. LED0 为低电平点亮，驱动内部已做取反，对外统一用"亮度"语义：
 *        0                = 全灭
 *        LED0_BRIGHT_MAX  = 最亮
 *   3. ESP32-S3 只支持 LEDC 低速模式（LEDC_LOW_SPEED_MODE）。
 *
 * ★ Gamma 校正（视觉柔和度）：
 *   人眼对亮度的感知接近指数关系（约 2.2 次方），而 PWM 占空比是线性的。
 *   如果直接把"亮度"当占空比写入，亮起/熄灭的过程会显得"暗部爬得快、亮部冲得猛"，
 *   呼吸效果生硬。
 *   本驱动在内部做 gamma 映射：占空比 = MAX * (亮度/MAX)^2
 *   （gamma≈2.0，用整数平方近似，不需要浮点库）。
 *   于是外部传入的 brightness 就是"人眼感知上的亮度"，渐变过程因此变得均匀柔和。
 *
 ****************************************************************************************************
 */

#ifndef __LED_H
#define __LED_H

#include "driver/ledc.h"


/* 引脚定义 */
#define LED0_GPIO_PIN    GPIO_NUM_1     /* LED0连接的GPIO端口 */

/* ---------------- LEDC(PWM) 参数 ---------------- */
#define LED0_LEDC_MODE       LEDC_LOW_SPEED_MODE    /* ESP32-S3 只有低速模式 */
#define LED0_LEDC_TIMER      LEDC_TIMER_0           /* 使用定时器0 */
#define LED0_LEDC_CHANNEL    LEDC_CHANNEL_0         /* 使用通道0 */
#define LED0_LEDC_DUTY_RES   LEDC_TIMER_10_BIT      /* 10位分辨率：占空比 0~1023 */
#define LED0_LEDC_FREQ_HZ    5000                   /* PWM 频率 5kHz，人眼不闪烁 */

/* 亮度上限：必须与 LED0_LEDC_DUTY_RES 保持一致
 * （10 位 -> 1023；若改成 12 位，这里要改成 (1u << 12) - 1u） */
#define LED0_BRIGHT_MAX      ((1u << 10) - 1u)

/* Gamma 曲线分段数：
 * 越大 -> 曲线越贴合、过渡越顺滑；代价是每段硬件渐变次数变多。
 * 32 段 @ 1s 半周期 => 每段约 31ms，实测足够平滑。 */
#define LED0_GAMMA_SEGMENTS  32

/* ---------------- 对外接口 ---------------- */

/**
 * @brief   直接设置亮度（非阻塞，立即生效）
 * @param   brightness  0 ~ LED0_BRIGHT_MAX，0=全灭，MAX=最亮
 *                      注意：这是"感知亮度"，驱动内部已做 gamma 校正
 */
void led_set_brightness(uint32_t brightness);

/**
 * @brief   亮度渐变到目标值（阻塞，直到渐变完成）
 * @note    渐变沿 gamma 曲线分段推进，每段交给 LEDC 硬件插值，
 *          因此既平滑又几乎不占 CPU。
 * @param   brightness  目标亮度 0 ~ LED0_BRIGHT_MAX
 * @param   time_ms     渐变耗时，单位 ms；为 0 时直接跳变
 */
void led_fade_to(uint32_t brightness, uint32_t time_ms);

/* 常亮 / 全灭 快捷接口 */
#define LED0_ON()            led_set_brightness(LED0_BRIGHT_MAX)
#define LED0_OFF()           led_set_brightness(0)

/* 函数声明 */
void led_init(void);     /* 初始化LED */

#endif
