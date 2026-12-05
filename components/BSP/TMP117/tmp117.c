/**
 ****************************************************************************************************
 * @file        tmp117.c
 * @brief       TMP117 高精度数字温度传感器驱动实现
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 本文件只负责"和芯片说话"：
 *   建立/复用 I2C1 共享总线 -> 找器件 -> 校验 ID -> 配转换模式 -> 读温度
 *
 * 不含任何滤波、校准、任务调度 —— 那些属于 service 层的职责。
 * 总线访问统一走 myiic1_lock()/myiic1_unlock()，与触摸、MPU6050 互斥。
 *
 ****************************************************************************************************
 */

#include <stdio.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

#include "myiic.h"
#include "tmp117.h"

const char *tmp117_tag = "tmp117";

/* ================================ 内部状态 ================================ */

static i2c_master_bus_handle_t tmp117_bus_handle = NULL;
static i2c_master_dev_handle_t tmp117_handle     = NULL;
static uint8_t  s_tmp117_addr  = 0;                 /* 实际响应的 7 位地址 */
static uint16_t s_tmp117_id    = 0;                 /* DEVICE_ID bit[11:0] */
static bool     s_tmp117_ready = false;

/* ================================ 底层读写 ================================ */

/**
 * @brief       向 TMP117 寄存器写入 16 位数据（大端）
 * @note        TMP117 的寄存器是 16 位的，多字节按 MSB 在前传输
 * @param       reg  : 寄存器地址
 * @param       val  : 16 位数值
 * @retval      ESP_OK 成功
 */
static esp_err_t tmp117_write_reg16(uint8_t reg, uint16_t val)
{
    esp_err_t ret;
    uint8_t buf[3];

    if (tmp117_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    buf[0] = reg;
    buf[1] = (uint8_t)(val >> 8);       /* 高字节在前 */
    buf[2] = (uint8_t)(val & 0xFF);

    myiic1_lock();
    ret = i2c_master_transmit(tmp117_handle, buf, sizeof(buf), TMP117_I2C_TIMEOUT_MS);
    myiic1_unlock();

    return ret;
}

/**
 * @brief       从 TMP117 寄存器读 16 位数据（大端），带重试
 * @param       reg  : 寄存器地址
 * @param       val  : 输出 16 位数值
 * @retval      ESP_OK 成功
 */
static esp_err_t tmp117_read_reg16(uint8_t reg, uint16_t *val)
{
    esp_err_t ret = ESP_FAIL;
    uint8_t buf[2] = {0};
    uint8_t retry;

    if (val == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (tmp117_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    for (retry = 0; retry < TMP117_READ_RETRY; retry++)
    {
        myiic1_lock();
        ret = i2c_master_transmit_receive(tmp117_handle, &reg, 1, buf, 2, TMP117_I2C_TIMEOUT_MS);
        myiic1_unlock();

        if (ret == ESP_OK)
        {
            *val = ((uint16_t)buf[0] << 8) | (uint16_t)buf[1];
            return ESP_OK;
        }

        vTaskDelay(pdMS_TO_TICKS(2));
    }

    return ret;
}

/* ================================ 换算 ================================ */

/**
 * @brief       原始值换算成 0.1 ℃ 为单位的整数
 * @note        1 LSB = 1/128 ℃，所以 ℃×10 = raw × 10 / 128 = raw × 5 / 64
 *              用整数运算，避免在中断/高频路径里引入浮点
 * @param       raw : 16 位补码原始值
 * @retval      ×10 后的温度（365 表示 36.5 ℃）
 */
static int16_t tmp117_raw_to_x10(int16_t raw)
{
    int32_t t = (int32_t)raw * 5;           /* = raw * 10 / 2 */

    /* 除以 64，四舍五入（负数向远离零的方向补偿半个单位） */
    if (t >= 0)
    {
        t = (t + 32) / 64;
    }
    else
    {
        t = (t - 32) / 64;
    }

    return (int16_t)t;
}

/**
 * @brief       摄氏度换算成原始值（用于写 TEMP_OFFSET / THIGH / TLOW）
 */
static int16_t tmp117_celsius_to_raw(float celsius)
{
    float counts = celsius * 128.0f;

    if (counts > 32767.0f)
    {
        counts = 32767.0f;
    }
    if (counts < -32768.0f)
    {
        counts = -32768.0f;
    }

    return (int16_t)((counts >= 0.0f) ? (counts + 0.5f) : (counts - 0.5f));
}

/* ================================ 对外接口 ================================ */

uint8_t tmp117_scan(void)
{
    uint8_t addr;
    uint8_t found = 0;

    if (myiic1_init() != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "I2C1 bus init failed");
        return 0;
    }

    ESP_LOGI(tmp117_tag, "scan I2C1 for TMP117 (0x48~0x4B):");

    for (addr = TMP117_ADDR_MIN; addr <= TMP117_ADDR_MAX; addr++)
    {
        myiic1_lock();
        esp_err_t probe_ret = i2c_master_probe(myiic1_bus_handle, addr, 50);
        myiic1_unlock();

        if (probe_ret == ESP_OK)
        {
            ESP_LOGI(tmp117_tag, "  found 0x%02X", addr);
            if (found == 0)
            {
                found = addr;               /* 记录第一个命中的地址 */
            }
        }
    }

    if (found == 0)
    {
        ESP_LOGW(tmp117_tag, "no device in 0x48~0x4B, check VDD=3V3 / SCL=IO38 / SDA=IO39");
    }

    return found;
}

esp_err_t tmp117_init(void)
{
    esp_err_t ret;
    uint16_t id_raw = 0;
    uint16_t cfg_read = 0;

    /* 幂等：已经初始化过就直接返回 */
    if (s_tmp117_ready)
    {
        return ESP_OK;
    }

    /* 1. 复用 I2C1 共享总线（与触摸、MPU6050 同一条） */
    ret = myiic1_init();
    if (ret != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "myiic1_init failed: %s", esp_err_to_name(ret));
        return ret;
    }
    tmp117_bus_handle = myiic1_bus_handle;

    /* 2. 扫描 0x48~0x4B，找到实际地址 */
    s_tmp117_addr = tmp117_scan();
    if (s_tmp117_addr == 0)
    {
        return ESP_ERR_NOT_FOUND;
    }

    /* 3. 把器件挂到总线上 */
    {
        i2c_device_config_t dev_conf =
        {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address  = s_tmp117_addr,
            .scl_speed_hz    = IIC1_SPEED_CLK,  /* 与 I2C1 共享总线统一 100 kHz */
        };

        ret = i2c_master_bus_add_device(tmp117_bus_handle, &dev_conf, &tmp117_handle);
        if (ret != ESP_OK)
        {
            ESP_LOGE(tmp117_tag, "add device failed: %s", esp_err_to_name(ret));
            tmp117_handle = NULL;
            return ret;
        }
    }

    /* 4. 读 DEVICE_ID 校验（bit[11:0] 为器件号，bit[15:12] 为版本） */
    ret = tmp117_read_reg16(TMP117_REG_DEVICE_ID, &id_raw);
    if (ret != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "read DEVICE_ID failed: %s", esp_err_to_name(ret));
        i2c_master_bus_rm_device(tmp117_handle);
        tmp117_handle = NULL;
        return ret;
    }

    s_tmp117_id = id_raw & 0x0FFF;

    if (s_tmp117_id == TMP117_DEVICE_ID)
    {
        ESP_LOGI(tmp117_tag, "found TMP117 at 0x%02X (ID=0x%04X, rev=%u)",
                 s_tmp117_addr, s_tmp117_id, (unsigned)(id_raw >> 12));
    }
    else if (s_tmp117_id == TMP117_DEVICE_ID_116)
    {
        ESP_LOGW(tmp117_tag, "found TMP116 at 0x%02X (ID=0x%04X), register compatible",
                 s_tmp117_addr, s_tmp117_id);
    }
    else
    {
        ESP_LOGE(tmp117_tag, "unknown device ID 0x%04X (expect 0x0117 / 0x0116)",
                 s_tmp117_id);
        i2c_master_bus_rm_device(tmp117_handle);
        tmp117_handle = NULL;
        return ESP_ERR_NOT_SUPPORTED;
    }

    /* 5. 写配置：连续转换 + 1 s 周期 + 8 次平均（= 0x0220，恰好是出厂默认值） */
    ret = tmp117_write_reg16(TMP117_REG_CONFIG, TMP117_CONFIG_VALUE);
    if (ret != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "write CONFIG failed: %s", esp_err_to_name(ret));
        i2c_master_bus_rm_device(tmp117_handle);
        tmp117_handle = NULL;
        return ret;
    }

    /* 6. 回读校验（只比对 CONV 与 AVG 字段，其余位由器件自己维护） */
    ret = tmp117_read_reg16(TMP117_REG_CONFIG, &cfg_read);
    if (ret != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "readback CONFIG failed: %s", esp_err_to_name(ret));
        i2c_master_bus_rm_device(tmp117_handle);
        tmp117_handle = NULL;
        return ret;
    }

    if ((cfg_read & (TMP117_CFG_MASK_CONV | TMP117_CFG_MASK_AVG)) !=
        (TMP117_CONFIG_VALUE & (TMP117_CFG_MASK_CONV | TMP117_CFG_MASK_AVG)))
    {
        ESP_LOGE(tmp117_tag, "CONFIG readback mismatch: 0x%04X (expect 0x%04X)",
                 cfg_read, TMP117_CONFIG_VALUE);
        i2c_master_bus_rm_device(tmp117_handle);
        tmp117_handle = NULL;
        return ESP_FAIL;
    }

    s_tmp117_ready = true;
    ESP_LOGI(tmp117_tag, "init done: 1 Hz continuous, 8x average, CONFIG=0x%04X", cfg_read);

    return ESP_OK;
}

bool tmp117_is_online(void)
{
    return s_tmp117_ready;
}

uint8_t tmp117_get_addr(void)
{
    return s_tmp117_addr;
}

uint16_t tmp117_get_device_id(void)
{
    return s_tmp117_id;
}

esp_err_t tmp117_read_raw(int16_t *raw)
{
    uint16_t val = 0;
    esp_err_t ret;

    if (raw == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_tmp117_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }

    ret = tmp117_read_reg16(TMP117_REG_TEMP, &val);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 0x8000 = -256 ℃，是上电后首次转换完成前的默认值，属于"还没准备好" */
    if (val == 0x8000)
    {
        return ESP_ERR_INVALID_STATE;
    }

    *raw = (int16_t)val;                /* 必须按有符号解析 */
    return ESP_OK;
}

esp_err_t tmp117_read_x10(int16_t *temp_x10)
{
    int16_t raw = 0;
    esp_err_t ret;

    if (temp_x10 == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    ret = tmp117_read_raw(&raw);
    if (ret != ESP_OK)
    {
        return ret;
    }

    *temp_x10 = tmp117_raw_to_x10(raw);
    return ESP_OK;
}

esp_err_t tmp117_read_celsius(float *celsius)
{
    int16_t raw = 0;
    esp_err_t ret;

    if (celsius == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    ret = tmp117_read_raw(&raw);
    if (ret != ESP_OK)
    {
        return ret;
    }

    *celsius = (float)raw * TMP117_LSB_C;
    return ESP_OK;
}

esp_err_t tmp117_read_config(uint16_t *config)
{
    if (config == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!s_tmp117_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }

    return tmp117_read_reg16(TMP117_REG_CONFIG, config);
}

esp_err_t tmp117_set_hw_offset(float offset_c)
{
    int16_t raw_offset;
    esp_err_t ret;

    if (!s_tmp117_ready)
    {
        return ESP_ERR_INVALID_STATE;
    }

    raw_offset = tmp117_celsius_to_raw(offset_c);

    ret = tmp117_write_reg16(TMP117_REG_TEMP_OFFSET, (uint16_t)raw_offset);
    if (ret != ESP_OK)
    {
        ESP_LOGE(tmp117_tag, "write TEMP_OFFSET failed: %s", esp_err_to_name(ret));
        return ret;
    }

    ESP_LOGI(tmp117_tag, "hw offset set to %.4f C (raw=%d)",
             (float)raw_offset * TMP117_LSB_C, raw_offset);

    return ESP_OK;
}

void tmp117_dump(void)
{
    uint16_t id = 0, cfg = 0, thigh = 0, tlow = 0, offs = 0, temp = 0;

    if (!s_tmp117_ready)
    {
        ESP_LOGW(tmp117_tag, "dump skipped: device not ready");
        return;
    }

    tmp117_read_reg16(TMP117_REG_DEVICE_ID,   &id);
    tmp117_read_reg16(TMP117_REG_CONFIG,      &cfg);
    tmp117_read_reg16(TMP117_REG_THIGH,       &thigh);
    tmp117_read_reg16(TMP117_REG_TLOW,        &tlow);
    tmp117_read_reg16(TMP117_REG_TEMP_OFFSET, &offs);
    tmp117_read_reg16(TMP117_REG_TEMP,        &temp);

    printf("\n[tmp117] +---------------- register quick view ----------------+\n");
    printf("[tmp117] | addr        : 0x%02X                                       |\n", s_tmp117_addr);
    printf("[tmp117] | DEVICE_ID   : 0x%04X  (id=0x%03X rev=%u)                  |\n",
           id, (unsigned)(id & 0x0FFF), (unsigned)(id >> 12));
    printf("[tmp117] | CONFIG      : 0x%04X  MOD=%u CONV=%u AVG=%u              |\n",
           cfg, (unsigned)((cfg >> TMP117_CFG_MOD_SHIFT) & 0x03),
           (unsigned)((cfg >> TMP117_CFG_CONV_SHIFT) & 0x07),
           (unsigned)((cfg >> TMP117_CFG_AVG_SHIFT) & 0x03));
    printf("[tmp117] | THIGH       : 0x%04X  = %7.3f C                          |\n",
           thigh, (double)((int16_t)thigh * TMP117_LSB_C));
    printf("[tmp117] | TLOW        : 0x%04X  = %7.3f C                          |\n",
           tlow, (double)((int16_t)tlow * TMP117_LSB_C));
    printf("[tmp117] | TEMP_OFFSET : 0x%04X  = %7.3f C                          |\n",
           offs, (double)((int16_t)offs * TMP117_LSB_C));
    printf("[tmp117] | TEMP_RESULT : 0x%04X  = %7.3f C                          |\n",
           temp, (double)((int16_t)temp * TMP117_LSB_C));
    printf("[tmp117] +---------------------------------------------------------+\n\n");
}
