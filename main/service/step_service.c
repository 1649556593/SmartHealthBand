/**
 ****************************************************************************************************
 * @file        step_service.c
 * @brief       运动与计步服务层实现（50 Hz MPU6050 采样 + BSP/PEDOMETER + app_data 同步）
 ****************************************************************************************************
 */

#include "step_service.h"

#include <inttypes.h>
#include <math.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "mpu6050.h"
#include "pedometer.h"
#include "app_data.h"

static const char *TAG = "step_service";

#define STEP_SAMPLE_PERIOD_MS       (1000 / PM_SAMPLE_HZ)   /* 20 ms -> 50 Hz */
#define STEP_RETRY_PERIOD_MS        2000                    /* 传感器未接时的重连间隔 */
#define STEP_SYNC_UI_PERIOD_MS      200                     /* 无步数变化时定期同步步频/状态 */
#define STEP_LOG_PERIOD_MS          1000                    /* 串口状态日志周期（1 秒） */
#define STEP_MAX_CONSEC_ERR         10                      /* 连续读取失败阈值 -> 触发重连 */
#define STEP_TASK_STACK             4096
#define STEP_TASK_PRIO              5

static TaskHandle_t          s_task = NULL;
static SemaphoreHandle_t     s_mutex = NULL;
static step_service_result_t s_result = {0};

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static void lock_state(void)
{
    if (s_mutex != NULL)
    {
        xSemaphoreTake(s_mutex, portMAX_DELAY);
    }
}

static void unlock_state(void)
{
    if (s_mutex != NULL)
    {
        xSemaphoreGive(s_mutex);
    }
}

static void sync_to_app_data(const step_service_result_t *res)
{
    app_data_set_steps(res->total_steps);
    app_data_set_cadence((uint16_t)(res->cadence_spm + 0.5f));
    app_data_set_active_min(res->active_min);
}

static void step_service_task(void *arg)
{
    mpu6050_data_t imu;
    TickType_t     last_wake;
    uint32_t       consec_err = 0;
    uint32_t       last_steps = 0;
    uint32_t       last_sync_ms = 0;
    uint32_t       last_log_ms = 0;
    uint32_t       active_sec_acc = 0;
    uint32_t       last_active_sec = 0;
    bool           sensor_ready = false;

    (void)arg;

    lock_state();
    pedometer_init(now_ms());
    memset(&s_result, 0, sizeof(s_result));
    unlock_state();

    while (1)
    {
        /* 1. 未连接或掉线时：每 2 秒重试初始化，不阻塞 UI 与其他服务 */
        if (!sensor_ready)
        {
            if (mpu6050_init() == ESP_OK)
            {
                sensor_ready = true;
                consec_err   = 0;
                last_wake    = xTaskGetTickCount();
                last_sync_ms = now_ms();
                last_log_ms  = last_sync_ms;
                last_active_sec = last_sync_ms / 1000u;

                lock_state();
                s_result.sensor_online = true;
                unlock_state();

                ESP_LOGI(TAG, "MPU6050 online, 50 Hz pedometer running");
            }
            else
            {
                lock_state();
                s_result.sensor_online = false;
                unlock_state();
                vTaskDelay(pdMS_TO_TICKS(STEP_RETRY_PERIOD_MS));
                continue;
            }
        }

        /* 2. 严格 50 Hz 采样 */
        if (mpu6050_read(&imu) != ESP_OK)
        {
            consec_err++;
            if (consec_err >= STEP_MAX_CONSEC_ERR)
            {
                ESP_LOGW(TAG, "MPU6050 read failed %" PRIu32 " times, reconnecting...", consec_err);
                sensor_ready = false;
                lock_state();
                s_result.sensor_online = false;
                s_result.cadence_spm   = 0.0f;
                unlock_state();
                continue;
            }
            vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(STEP_SAMPLE_PERIOD_MS));
            continue;
        }

        consec_err = 0;
        uint32_t now = now_ms();

        /* 3. 喂给 BSP/PEDOMETER 纯算法并更新快照 */
        step_service_result_t snap;
        lock_state();
        pedometer_update(imu.acc_x, imu.acc_y, imu.acc_z, now);

        s_result.total_steps    = pedometer_steps();
        s_result.cadence_spm    = pedometer_cadence_spm();
        s_result.steps_in_5min  = pedometer_steps_in_window();
        s_result.valid_activity = pedometer_is_active();
        s_result.sensor_online  = true;

        /* 累计活跃时长（有步频或处于有效活动时按秒累加，满 60 秒进位为 1 分钟） */
        uint32_t cur_sec = now / 1000u;
        if (cur_sec != last_active_sec)
        {
            last_active_sec = cur_sec;
            if ((s_result.cadence_spm > 0.0f) || s_result.valid_activity)
            {
                active_sec_acc++;
                s_result.active_min = (uint16_t)(active_sec_acc / 60u);
            }
        }

        snap = s_result;
        unlock_state();

        /* 4. 步数变化立即同步到 app_data；否则每 200 ms 同步一次（更新步频归零/活跃时长） */
        if ((snap.total_steps != last_steps) || ((now - last_sync_ms) >= STEP_SYNC_UI_PERIOD_MS))
        {
            if (snap.total_steps != last_steps)
            {
                last_steps = snap.total_steps;
                ESP_LOGI(TAG, "step=%" PRIu32 " cadence=%.0f spm 5min=%" PRIu32 "%s",
                         snap.total_steps, snap.cadence_spm, snap.steps_in_5min,
                         snap.valid_activity ? " [ACTIVE]" : "");
            }
            last_sync_ms = now;
            sync_to_app_data(&snap);
        }

        /* 5. 每秒打印一次传感器与计步状态，便于串口直观监视 */
        if ((now - last_log_ms) >= STEP_LOG_PERIOD_MS)
        {
            float svm = sqrtf(imu.acc_x * imu.acc_x +
                              imu.acc_y * imu.acc_y +
                              imu.acc_z * imu.acc_z);
            last_log_ms = now;
            ESP_LOGI(TAG, "steps=%" PRIu32 " cad=%.0f spm | a=(%+.2f,%+.2f,%+.2f) |a|=%.2fg T=%.1fC 5min=%" PRIu32 "%s",
                     snap.total_steps, snap.cadence_spm,
                     imu.acc_x, imu.acc_y, imu.acc_z, svm, imu.temperature,
                     snap.steps_in_5min, snap.valid_activity ? " [ACTIVE]" : "");
        }

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(STEP_SAMPLE_PERIOD_MS));
    }
}

void step_service_start(void)
{
    if (s_task != NULL)
    {
        return;
    }

    if (s_mutex == NULL)
    {
        s_mutex = xSemaphoreCreateMutex();
    }

    /* 通知数据层：运动步数由真实传感器服务驱动，关闭测试步数覆写 */
    app_data_set_real_sport(true);

    if (xTaskCreate(step_service_task, "step_service", STEP_TASK_STACK, NULL, STEP_TASK_PRIO, &s_task) != pdPASS)
    {
        ESP_LOGE(TAG, "create step_service task failed");
        s_task = NULL;
    }
}

void step_service_stop(void)
{
    if (s_task != NULL)
    {
        vTaskDelete(s_task);
        s_task = NULL;
    }
}

void step_service_reset(void)
{
    step_service_result_t snap;

    lock_state();
    pedometer_reset(now_ms());
    s_result.total_steps    = 0;
    s_result.cadence_spm    = 0.0f;
    s_result.steps_in_5min  = 0;
    s_result.active_min     = 0;
    s_result.valid_activity = false;
    snap = s_result;
    unlock_state();

    sync_to_app_data(&snap);
}

void step_service_mute(uint32_t duration_ms)
{
    lock_state();
    pedometer_mute(now_ms(), duration_ms);
    unlock_state();
}

void step_service_get(step_service_result_t *out)
{
    if (out == NULL)
    {
        return;
    }

    lock_state();
    *out = s_result;
    unlock_state();
}
