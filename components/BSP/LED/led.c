/**
 ****************************************************************************************************
 * @file        led.c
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
 ****************************************************************************************************
 */

#include "led.h"
#include <stdbool.h>


/* 当前"感知亮度"（0 ~ LED0_BRIGHT_MAX）。
 * 渐变需要知道起点，而 LEDC 寄存器里存的是经过 gamma 映射的占空比，
 * 反推回感知亮度不方便，所以这里自己缓存一份。 */
static uint32_t s_brightness = 0;
static bool     s_led_inited = false;


/**
 * @brief       感知亮度 -> 线性占空比（gamma 校正）
 * @note        duty = MAX * (brightness/MAX)^2
 *              直接用整数平方近似 gamma≈2.0，不引入浮点运算，
 *              在 10 位分辨率下精度完全够用。
 * @param       brightness  感知亮度 0 ~ LED0_BRIGHT_MAX
 * @retval      线性占空比 0 ~ LED0_BRIGHT_MAX
 */
static uint32_t gamma_to_linear(uint32_t brightness)
{
    /* 用 uint64 防止 brightness 的平方溢出 32 位 */
    return (uint32_t)(((uint64_t)brightness * brightness) / LED0_BRIGHT_MAX);
}


/**
 * @brief       感知亮度 -> LEDC 占空比（含极性取反）
 * @note        LED0 是低电平点亮：占空比越大，高电平越多，灯越暗。
 * @param       brightness  感知亮度 0 ~ LED0_BRIGHT_MAX
 * @retval      写进 LEDC 的占空比 0 ~ LED0_BRIGHT_MAX
 */
static uint32_t brightness_to_duty(uint32_t brightness)
{
    if (brightness > LED0_BRIGHT_MAX)
    {
        brightness = LED0_BRIGHT_MAX;
    }

    return LED0_BRIGHT_MAX - gamma_to_linear(brightness);
}


/**
 * @brief       初始化LED（LEDC-PWM 模式）
 * @param       无
 * @retval      无
 */
void led_init(void)
{
    if (s_led_inited)
    {
        return;
    }

    /* 1. 配置 LEDC 定时器：决定 PWM 频率和占空比分辨率 */
    ledc_timer_config_t timer_cfg = {
        .speed_mode      = LED0_LEDC_MODE,
        .duty_resolution = LED0_LEDC_DUTY_RES,
        .timer_num       = LED0_LEDC_TIMER,
        .freq_hz         = LED0_LEDC_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    /* 2. 配置 LEDC 通道：绑定 GPIO，并让该引脚自动被 LEDC 接管
     *    duty 给最大占空比 == 一直输出高电平 == LED 熄灭（低电平点亮） */
    ledc_channel_config_t ch_cfg = {
        .gpio_num   = LED0_GPIO_PIN,
        .speed_mode = LED0_LEDC_MODE,
        .channel    = LED0_LEDC_CHANNEL,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LED0_LEDC_TIMER,
        .duty       = LED0_BRIGHT_MAX,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));

    /* 3. 注册硬件渐变功能（内部会挂一个中断，WAIT_DONE 模式需要它） */
    ESP_ERROR_CHECK(ledc_fade_func_install(0));

    s_brightness = 0;   /* 初始状态：熄灭 */
    s_led_inited = true;
}


/**
 * @brief       直接设置亮度（非阻塞）
 * @param       brightness  0 ~ LED0_BRIGHT_MAX
 * @retval      无
 */
void led_set_brightness(uint32_t brightness)
{
    if (brightness > LED0_BRIGHT_MAX)
    {
        brightness = LED0_BRIGHT_MAX;
    }

    ESP_ERROR_CHECK(ledc_set_duty(LED0_LEDC_MODE, LED0_LEDC_CHANNEL, brightness_to_duty(brightness)));
    ESP_ERROR_CHECK(ledc_update_duty(LED0_LEDC_MODE, LED0_LEDC_CHANNEL));

    s_brightness = brightness;
}


/**
 * @brief       亮度渐变到目标值（阻塞，直到渐变完成）
 * @note        实现思路：
 *              把整段渐变按"感知亮度"等分成 LED0_GAMMA_SEGMENTS 段，
 *              每段的起止亮度先经 gamma 映射成占空比，再交给 LEDC 硬件去插值。
 *              这样最终亮度曲线近似 (t)^2，也就是人眼看起来均匀的过渡。
 *
 *              为什么不能直接一次性 fade？
 *              因为 ledc_set_fade_with_time() 的插值是【占空比线性】的，
 *              那正是"视觉生硬"的根源。
 *
 * @param       brightness  目标亮度 0 ~ LED0_BRIGHT_MAX
 * @param       time_ms     渐变总耗时（ms）
 * @retval      无
 */
void led_fade_to(uint32_t brightness, uint32_t time_ms)
{
    if (brightness > LED0_BRIGHT_MAX)
    {
        brightness = LED0_BRIGHT_MAX;
    }

    if (time_ms == 0)                       /* 时间为0直接跳变 */
    {
        led_set_brightness(brightness);
        return;
    }

    /* 分段：时间太短时少分几段，保证每段至少 1ms */
    uint32_t seg = LED0_GAMMA_SEGMENTS;
    if (seg > time_ms)
    {
        seg = time_ms;
    }
    uint32_t seg_ms = time_ms / seg;

    int32_t  from      = (int32_t)s_brightness;
    int32_t  to        = (int32_t)brightness;
    uint32_t last_duty = brightness_to_duty(s_brightness);
    uint32_t acc_ms    = 0;                 /* 被跳过的段累计的时间，补到下一段上 */

    for (uint32_t i = 1; i <= seg; i++)
    {
        /* 感知亮度线性推进（时间轴上是匀速的） */
        uint32_t p    = (uint32_t)(from + (to - from) * (int32_t)i / (int32_t)seg);
        uint32_t duty = brightness_to_duty(p);      /* gamma 映射后才是真实占空比 */

        acc_ms += seg_ms;

        /* 占空比没变化（gamma 曲线在暗部很平坦，相邻段可能取整到同一个值）。
         * 此时必须跳过：目标占空比等于当前占空比时，LEDC 内部会把 scale 置 0
         * 直接写寄存器，而 ledc_fade_start(WAIT_DONE) 要等中断给的信号量，
         * 容易永久阻塞。 */
        if (duty == last_duty)
        {
            continue;
        }

        ESP_ERROR_CHECK(ledc_set_fade_with_time(LED0_LEDC_MODE,
                                                LED0_LEDC_CHANNEL,
                                                duty,
                                                (int)acc_ms));
        ESP_ERROR_CHECK(ledc_fade_start(LED0_LEDC_MODE,
                                        LED0_LEDC_CHANNEL,
                                        LEDC_FADE_WAIT_DONE));

        last_duty = duty;
        acc_ms    = 0;
    }

    /* 收尾：对齐到精确目标值（上面的分段可能有取整误差），
     * 同时把 s_brightness 更新为准确值。 */
    led_set_brightness(brightness);
}
