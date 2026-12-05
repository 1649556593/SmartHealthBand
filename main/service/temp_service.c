/**
 ****************************************************************************************************
 * @file        temp_service.c
 * @brief       体温服务层实现
 ****************************************************************************************************
 * @attention
 *
 * 处理链（每一帧）:
 *   ① 读原始温度  ->  ② 通信/范围/变化率三重校验  ->  ③ 3 点中值滤波
 *   ->  ④ 一阶低通  ->  ⑤ 加校准偏移  ->  ⑥ 写 app_data
 *
 * 任何一帧被丢弃都不会影响已有显示值（保持上一帧），避免界面闪烁。
 *
 ****************************************************************************************************
 */

#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"

#include "tmp117.h"
#include "app_data.h"
#include "temp_service.h"

static const char *TAG = "temp_service";

/** 调试日志周期：每 N 帧打印一次温度链路（1 Hz 采样下 5 帧 = 5 秒） */
#define TEMP_SERVICE_LOG_EVERY      5

/* ================================ 内部状态 ================================ */

static TaskHandle_t       s_task      = NULL;
static SemaphoreHandle_t  s_lock      = NULL;
static temp_service_result_t s_res    = {0};

/* 滤波状态 */
static int16_t  s_hist[3]     = {0};        /* 中值窗口 */
static uint8_t  s_hist_cnt    = 0;
static int16_t  s_ema_x10     = 0;          /* 低通输出（皮肤温度） */
static bool     s_ema_valid   = false;
static int16_t  s_last_good     = 0;        /* 上一帧有效原始值，用于变化率判断 */
static bool     s_has_last      = false;
static uint8_t  s_rate_consec   = 0;        /* 连续变化率超限帧数：>=3 说明真实大幅升温/降温，放行重同步 */
static int16_t  s_offset_x10    = TEMP_SERVICE_OFFSET_X10_DEFAULT;

/* ================================ 内部工具 ================================ */

/**
 * @brief       把 0.1 ℃ 为单位的整数格式化成 "36.5" 这样的字符串
 * @note        缓冲区由调用者提供，返回值即 buf 本身，便于直接放进 printf 参数
 */
static const char *fmt_x10(int16_t v, char *buf, size_t len)
{
    int16_t a = (v < 0) ? (int16_t)(-v) : v;

    snprintf(buf, len, "%s%d.%d", (v < 0) ? "-" : "", (int)(a / 10), (int)(a % 10));
    return buf;
}

/**
 * @brief       三数取中
 */
static int16_t median3(int16_t a, int16_t b, int16_t c)
{
    int16_t mx = (a > b) ? ((a > c) ? a : c) : ((b > c) ? b : c);
    int16_t mn = (a < b) ? ((a < c) ? a : c) : ((b < c) ? b : c);

    return (int16_t)(a + b + c - mx - mn);
}

/**
 * @brief       三级校验 + 中值 + 低通
 * @param       raw_x10 原始读数（×10）
 * @param       out     输出滤波后的皮肤温度（×10）
 * @retval      true 有效；false 本帧被丢弃
 */
static bool temp_filter(int16_t raw_x10, int16_t *out)
{
    /* ---- ① 物理范围校验：挡掉 0x0000 / 0xFFFF 之类的坏帧 ---- */
    if (raw_x10 < TEMP_SERVICE_VALID_MIN_X10 || raw_x10 > TEMP_SERVICE_VALID_MAX_X10)
    {
        s_res.reject_range++;
        return false;
    }

    /* ---- ② 变化率校验：1 秒内跳变超过 1 ℃ 判为野值；
     * 若连续 3 帧均如此，说明温度真实跃变（如戴上手腕/手指触碰测试），自动重同步避免锁死 ---- */
    if (s_has_last)
    {
        int32_t d = (int32_t)raw_x10 - s_last_good;

        if (d < 0)
        {
            d = -d;
        }

        if (d > TEMP_SERVICE_RATE_MAX_X10_S)
        {
            s_rate_consec++;
            if (s_rate_consec < 3)
            {
                s_res.reject_rate++;
                return false;
            }
            /* 连续 3 帧稳定在新温度，重同步滤波基线 */
            s_hist_cnt    = 0;
            s_ema_valid   = false;
            s_rate_consec = 0;
        }
        else
        {
            s_rate_consec = 0;
        }
    }

    s_last_good = raw_x10;
    s_has_last  = true;

    /* ---- ③ 3 点中值：再挡一次孤立尖峰 ---- */
    s_hist[2] = s_hist[1];
    s_hist[1] = s_hist[0];
    s_hist[0] = raw_x10;

    if (s_hist_cnt < 3)
    {
        s_hist_cnt++;
    }

    int16_t mid = raw_x10;

    if (s_hist_cnt >= 3)
    {
        mid = median3(s_hist[0], s_hist[1], s_hist[2]);
    }

    /* ---- ④ 一阶低通 ---- */
    if (!s_ema_valid)
    {
        s_ema_x10   = mid;
        s_ema_valid = true;
    }
    else
    {
        float y = (float)s_ema_x10 + TEMP_SERVICE_EMA_ALPHA * ((float)mid - (float)s_ema_x10);

        s_ema_x10 = (int16_t)((y >= 0.0f) ? (y + 0.5f) : (y - 0.5f));
    }

    *out = s_ema_x10;
    return true;
}

/**
 * @brief       滤波后的皮肤温度加上校准偏移，得到腋温量级的显示值
 */
static int16_t temp_apply_offset(int16_t skin_x10)
{
    return (int16_t)(skin_x10 + s_offset_x10);
}

/* ================================ 任务 ================================ */

static void temp_task(void *arg)
{
    TickType_t last_wake = xTaskGetTickCount();
    uint32_t   frame     = 0;

    (void)arg;

    ESP_LOGI(TAG, "temp service started: %d Hz, offset=%.1f C",
             1000 / TEMP_SERVICE_PERIOD_MS, (double)s_offset_x10 / 10.0);

    while (1)
    {
        int16_t skin_x10 = 0;

        /* ---- 传感器没初始化成功：定期重连 ---- */
        if (!tmp117_is_online())
        {
            if (tmp117_init() != ESP_OK)
            {
                if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY);
                s_res.sensor_online = false;
                s_res.valid         = false;
                s_res.retry_cnt++;
                if (s_lock != NULL) xSemaphoreGive(s_lock);
                vTaskDelay(pdMS_TO_TICKS(TEMP_SERVICE_RETRY_MS));
                continue;
            }

            /* 重连成功：清空滤波历史并重置周期基线，避免 vTaskDelayUntil 突发补跑 */
            if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY);
            s_hist_cnt    = 0;
            s_ema_valid   = false;
            s_has_last    = false;
            s_rate_consec = 0;
            if (s_lock != NULL) xSemaphoreGive(s_lock);
            last_wake = xTaskGetTickCount();
            ESP_LOGI(TAG, "TMP117 reconnected at 0x%02X", tmp117_get_addr());
        }

        /* ---- 读一帧 ---- */
        if (tmp117_read_x10(&skin_x10) != ESP_OK)
        {
            if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY);
            s_res.reject_comm++;
            s_res.sensor_online = false;
            s_res.valid         = false;
            if (s_lock != NULL) xSemaphoreGive(s_lock);
            vTaskDelay(pdMS_TO_TICKS(TEMP_SERVICE_PERIOD_MS));
            last_wake = xTaskGetTickCount();
            continue;
        }

        int16_t display_x10 = 0;
        bool    valid_frame = false;
        temp_service_result_t snap;

        if (s_lock != NULL) xSemaphoreTake(s_lock, portMAX_DELAY);

        s_res.sensor_online = true;
        s_res.raw_x10       = skin_x10;

        /* ---- 校验 + 滤波 ---- */
        int16_t filtered = 0;

        if (temp_filter(skin_x10, &filtered))
        {
            display_x10 = temp_apply_offset(filtered);
            valid_frame = true;

            s_res.skin_x10 = filtered;
            s_res.temp_x10 = display_x10;
            s_res.valid    = true;
            s_res.ok_cnt++;
        }
        else
        {
            /* 本帧被丢弃：保持上一次显示值，不写 app_data */
            s_res.valid = false;
        }

        snap = s_res;
        if (s_lock != NULL) xSemaphoreGive(s_lock);

        if (valid_frame)
        {
            /* ---- 写入数据桥，界面自动刷新 ---- */
            app_data_set_body_temp(display_x10);
        }

        /* ---- 周期性打印温度链路，便于串口直接监视 ---- */
        frame++;
        if ((frame % TEMP_SERVICE_LOG_EVERY) == 0)
        {
            char b_raw[10], b_skin[10], b_out[10];

            ESP_LOGI(TAG, "raw=%sC skin=%sC out=%sC | ok=%lu rng=%lu rate=%lu comm=%lu%s",
                     fmt_x10(snap.raw_x10,  b_raw,  sizeof(b_raw)),
                     fmt_x10(snap.skin_x10, b_skin, sizeof(b_skin)),
                     fmt_x10(snap.temp_x10, b_out,  sizeof(b_out)),
                     (unsigned long)snap.ok_cnt,
                     (unsigned long)snap.reject_range,
                     (unsigned long)snap.reject_rate,
                     (unsigned long)snap.reject_comm,
                     (snap.sensor_online ? "" : " [OFFLINE]"));
        }

        /* 交给 FreeRTOS 调度，保证周期准确（不用 vTaskDelay 以免累积误差） */
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(TEMP_SERVICE_PERIOD_MS));
    }
}

/* ================================ 对外接口 ================================ */

void temp_service_start(void)
{
    if (s_task != NULL)
    {
        ESP_LOGW(TAG, "already started");
        return;
    }

    if (s_lock == NULL)
    {
        s_lock = xSemaphoreCreateMutex();
    }

    memset(&s_res, 0, sizeof(s_res));
    s_res.offset_x10 = s_offset_x10;

    /* 先尝试初始化一次，失败也不阻断任务（任务里会自动重连） */
    if (tmp117_init() == ESP_OK)
    {
        s_res.sensor_online = true;
    }
    else
    {
        ESP_LOGW(TAG, "TMP117 not ready, task will retry every %d ms", TEMP_SERVICE_RETRY_MS);
    }

    /* 告诉 app_data：体温由真实服务驱动，demo 不要再覆盖 */
    app_data_set_real_temp(true);

    BaseType_t ret = xTaskCreate(temp_task, "temp_service",
                                 TEMP_SERVICE_TASK_STACK, NULL,
                                 TEMP_SERVICE_TASK_PRIO, &s_task);

    if (ret != pdPASS)
    {
        ESP_LOGE(TAG, "create task failed");
        s_task = NULL;
        app_data_set_real_temp(false);
    }
}

void temp_service_stop(void)
{
    if (s_task != NULL)
    {
        vTaskDelete(s_task);
        s_task = NULL;
        app_data_set_real_temp(false);
        ESP_LOGI(TAG, "stopped");
    }
}

void temp_service_set_offset_x10(int16_t offset_x10)
{
    if (s_lock != NULL)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    s_offset_x10     = offset_x10;
    s_res.offset_x10 = offset_x10;

    if (s_lock != NULL)
    {
        xSemaphoreGive(s_lock);
    }

    ESP_LOGI(TAG, "offset set to %.1f C", (double)offset_x10 / 10.0);
}

int16_t temp_service_get_offset_x10(void)
{
    return s_offset_x10;
}

bool temp_service_online(void)
{
    return s_res.sensor_online;
}

void temp_service_get(temp_service_result_t *out)
{
    if (out == NULL)
    {
        return;
    }

    if (s_lock != NULL)
    {
        xSemaphoreTake(s_lock, portMAX_DELAY);
    }

    *out = s_res;

    if (s_lock != NULL)
    {
        xSemaphoreGive(s_lock);
    }
}
