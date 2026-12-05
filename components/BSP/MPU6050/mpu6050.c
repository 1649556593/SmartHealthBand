/**
 ****************************************************************************************************
 * @file        mpu6050.c
 * @brief       MPU6050（GY-521 模块）六轴传感器驱动 —— 源文件
 ****************************************************************************************************
 * @attention
 *
 * 实验平台: 正点原子 DNESP32S3 开发板
 * 接线说明: I2C1（P1 排针），SCL=IO38(P1-18), SDA=IO39(P1-17), AD0 接地(0x68)
 * 总线管理: 统一复用 BSP/MYIIC 的 myiic1_init()，与 GT9xxx 触摸屏安全共享 I2C1 总线
 *
 ****************************************************************************************************
 */

#include "mpu6050.h"

const char *mpu6050_tag = "mpu6050";
i2c_master_bus_handle_t mpu6050_bus_handle = NULL;  /* 指向共享 I2C1 总线句柄 */
i2c_master_dev_handle_t mpu6050_handle = NULL;      /* MPU6050 器件句柄 */
uint8_t mpu6050_id = 0;                             /* WHO_AM_I 读到的器件 ID */
static uint8_t s_mpu6050_addr = MPU6050_ADDR;       /* 实际响应的 7 位地址（0x68/0x69） */

/**
 * @brief       初始化/获取共享 I2C1 总线（SCL=IO38, SDA=IO39）
 * @retval      ESP_OK: 总线就绪；其他: 失败
 */
esp_err_t mpu6050_i2c_init(void)
{
    esp_err_t ret = myiic1_init();
    if (ret == ESP_OK)
    {
        mpu6050_bus_handle = myiic1_bus_handle;
    }
    return ret;
}

/**
 * @brief       向 MPU6050 寄存器写入一个字节
 */
static esp_err_t mpu6050_register_write_byte(uint8_t reg, uint8_t data)
{
    esp_err_t ret;
    uint8_t buf[2] = { reg, data };

    if (mpu6050_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    myiic1_lock();
    ret = i2c_master_transmit(mpu6050_handle, buf, sizeof(buf), MPU6050_I2C_TIMEOUT_MS);
    myiic1_unlock();
    return ret;
}

/**
 * @brief       从 MPU6050 寄存器连续读取数据（带互斥锁与重试）
 */
esp_err_t mpu6050_register_read(uint8_t reg, uint8_t *data, size_t len)
{
    esp_err_t ret = ESP_FAIL;
    uint8_t retry;

    if (data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (mpu6050_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    for (retry = 0; retry < MPU6050_READ_RETRY; retry++)
    {
        myiic1_lock();
        ret = i2c_master_transmit_receive(mpu6050_handle, &reg, 1, data, len, MPU6050_I2C_TIMEOUT_MS);
        myiic1_unlock();
        if (ret == ESP_OK)
        {
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }

    return ret;
}

/**
 * @brief       在指定 7 位地址上添加 MPU6050 并探测 WHO_AM_I
 */
static esp_err_t mpu6050_try_add_addr(uint8_t addr, uint8_t *out_id)
{
    i2c_device_config_t dev_conf = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .scl_speed_hz    = MPU6050_I2C_SPEED,
        .device_address  = addr,
    };
    esp_err_t ret;

    ret = i2c_master_bus_add_device(mpu6050_bus_handle, &dev_conf, &mpu6050_handle);
    if (ret != ESP_OK)
    {
        mpu6050_handle = NULL;
        return ret;
    }

    ret = mpu6050_register_read(MPU6050_REG_WHO_AM_I, out_id, 1);
    if (ret != ESP_OK)
    {
        i2c_master_bus_rm_device(mpu6050_handle);
        mpu6050_handle = NULL;
        return ret;
    }

    s_mpu6050_addr = addr;
    return ESP_OK;
}

/**
 * @brief       初始化 MPU6050
 * @note        流程: 获取 I2C1 -> 探测 0x68/0x69 & 读 WHO_AM_I -> 软复位 -> 唤醒+PLL
 *                    -> 使能六轴 -> 配置采样率(50Hz)/DLPF(21Hz)/量程(±500°/s, ±4g) -> 回读校验
 * @retval      ESP_OK: 初始化成功；其他: 失败
 */
esp_err_t mpu6050_init(void)
{
    esp_err_t ret;
    uint8_t id = 0;
    uint8_t value = 0;

    ret = mpu6050_i2c_init();
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 1. 挂接设备并读 WHO_AM_I（若尚未挂接，先试 0x68 再试 0x69） */
    if (mpu6050_handle == NULL)
    {
        ret = mpu6050_try_add_addr(MPU6050_ADDR, &id);
        if (ret != ESP_OK)
        {
            ret = mpu6050_try_add_addr(MPU6050_ADDR_ALT, &id);
            if (ret != ESP_OK)
            {
                ESP_LOGW(mpu6050_tag, "no response at 0x%02X/0x%02X on I2C1 (SCL=IO%d, SDA=IO%d)",
                         MPU6050_ADDR, MPU6050_ADDR_ALT, MPU6050_SCL_GPIO, MPU6050_SDA_GPIO);
                return ESP_ERR_NOT_FOUND;
            }
        }
    }
    else
    {
        ret = mpu6050_register_read(MPU6050_REG_WHO_AM_I, &id, 1);
        if (ret != ESP_OK)
        {
            ESP_LOGE(mpu6050_tag, "read WHO_AM_I failed: %s", esp_err_to_name(ret));
            return ret;
        }
    }

    mpu6050_id = id;

    if (id == MPU6050_ID_MPU6050)
    {
        ESP_LOGI(mpu6050_tag, "chip: MPU6050 @0x%02X (WHO_AM_I=0x68)", s_mpu6050_addr);
    }
    else if (id == MPU6050_ID_MPU6500)
    {
        ESP_LOGW(mpu6050_tag, "chip: MPU6500/6555 compatible @0x%02X (WHO_AM_I=0x70)", s_mpu6050_addr);
    }
    else if (id == MPU6050_ID_MPU9250)
    {
        ESP_LOGW(mpu6050_tag, "chip: MPU9250 compatible @0x%02X (WHO_AM_I=0x71)", s_mpu6050_addr);
    }
    else
    {
        /* 与 37_mpu6050_pedometer 保持一致：非标准 ID（如 0x98 兼容片）告警但不直接退出 */
        ESP_LOGW(mpu6050_tag, "WHO_AM_I = 0x%02X (expect 0x68), compatible/clone chip, continuing...", id);
    }

    /* 2. 软复位（复位后进入睡眠模式） */
    ret = mpu6050_register_write_byte(MPU6050_REG_PWR_MGMT_1, 0x80);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "reset failed: %s", esp_err_to_name(ret));
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(100));

    /* 3. 唤醒并选择 PLL(X 轴陀螺)作为时钟源 */
    ret = mpu6050_register_write_byte(MPU6050_REG_PWR_MGMT_1, 0x01);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "wake up failed: %s", esp_err_to_name(ret));
        return ret;
    }
    vTaskDelay(pdMS_TO_TICKS(20));

    /* 显式使能全部 6 轴 */
    ret = mpu6050_register_write_byte(MPU6050_REG_PWR_MGMT_2, 0x00);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 4. 配置 DLPF（RM-MPU-6000A Section 4.3: MPU6050 与 MPU6500 的 DLPF_CFG 均位于 bit[2:0]）
     *    DLPF_CFG = 4 -> 陀螺基准输出率 1kHz，加速度带宽 21Hz / 陀螺带宽 20Hz */
    ret = mpu6050_register_write_byte(MPU6050_REG_CONFIG, MPU6050_DLPF_CFG_21HZ);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 5. 采样率分频: 1000Hz / (1 + 19) = 50Hz */
    ret = mpu6050_register_write_byte(MPU6050_REG_SMPLRT_DIV, MPU6050_SMPLRT_DIV_50HZ);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 6. 陀螺量程: ±500 °/s */
    ret = mpu6050_register_write_byte(MPU6050_REG_GYRO_CONFIG, MPU6050_GYRO_FS_500DPS);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 7. 加速度量程: ±4 g */
    ret = mpu6050_register_write_byte(MPU6050_REG_ACCEL_CONFIG, MPU6050_ACCEL_FS_4G);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 8. 寄存器回读校验 */
    ret = mpu6050_register_read(MPU6050_REG_PWR_MGMT_1, &value, 1);
    if (ret != ESP_OK || (value & 0x40) != 0)
    {
        ESP_LOGE(mpu6050_tag, "PWR_MGMT_1 readback = 0x%02X (still sleeping)", value);
        return ESP_FAIL;
    }

    ret = mpu6050_register_read(MPU6050_REG_CONFIG, &value, 1);
    if (ret != ESP_OK || (value & 0x07) != MPU6050_DLPF_CFG_21HZ)
    {
        ESP_LOGE(mpu6050_tag, "CONFIG readback = 0x%02X (expect 0x%02X)", value, MPU6050_DLPF_CFG_21HZ);
        return ESP_FAIL;
    }

    ret = mpu6050_register_read(MPU6050_REG_SMPLRT_DIV, &value, 1);
    if (ret != ESP_OK || value != MPU6050_SMPLRT_DIV_50HZ)
    {
        ESP_LOGE(mpu6050_tag, "SMPLRT_DIV readback = 0x%02X (expect 0x%02X)", value, MPU6050_SMPLRT_DIV_50HZ);
        return ESP_FAIL;
    }

    ret = mpu6050_register_read(MPU6050_REG_GYRO_CONFIG, &value, 1);
    if (ret != ESP_OK || value != MPU6050_GYRO_FS_500DPS)
    {
        ESP_LOGE(mpu6050_tag, "GYRO_CONFIG readback = 0x%02X", value);
        return ESP_FAIL;
    }

    ret = mpu6050_register_read(MPU6050_REG_ACCEL_CONFIG, &value, 1);
    if (ret != ESP_OK || value != MPU6050_ACCEL_FS_4G)
    {
        ESP_LOGE(mpu6050_tag, "ACCEL_CONFIG readback = 0x%02X", value);
        return ESP_FAIL;
    }

    ESP_LOGI(mpu6050_tag, "init ok @0x%02X: 50Hz, DLPF=21Hz, +-4g, +-500dps", s_mpu6050_addr);
    return ESP_OK;
}

/**
 * @brief       读取 MPU6050 的 14 字节原始数据（同采样时刻突发读）
 */
esp_err_t mpu6050_read_raw(mpu6050_raw_data_t *raw)
{
    esp_err_t ret;
    uint8_t buf[14];

    if (raw == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (mpu6050_handle == NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    for (uint8_t attempt = 0; attempt < MPU6050_READ_RETRY; attempt++)
    {
        ret = mpu6050_register_read(MPU6050_REG_ACCEL_XOUT_H, buf, sizeof(buf));
        if (ret != ESP_OK)
        {
            return ret;
        }

        raw->acc_x       = (int16_t)(((uint16_t)buf[0]  << 8) | buf[1]);
        raw->acc_y       = (int16_t)(((uint16_t)buf[2]  << 8) | buf[3]);
        raw->acc_z       = (int16_t)(((uint16_t)buf[4]  << 8) | buf[5]);
        raw->temperature = (int16_t)(((uint16_t)buf[6]  << 8) | buf[7]);
        raw->gyro_x      = (int16_t)(((uint16_t)buf[8]  << 8) | buf[9]);
        raw->gyro_y      = (int16_t)(((uint16_t)buf[10] << 8) | buf[11]);
        raw->gyro_z      = (int16_t)(((uint16_t)buf[12] << 8) | buf[13]);

        /* 过滤 I2C 总线干扰产生的半截零帧（后半段截断为 0、或全 0 / 全 0xFF），
         * 防止单帧 0g 毛刺被计步算法误判成一步 */
        bool zero_tail = (raw->temperature == 0 &&
                          (raw->acc_z == 0 ||
                           (raw->gyro_x == 0 && raw->gyro_y == 0 && raw->gyro_z == 0)));
        bool all_zero  = (raw->acc_x == 0 && raw->acc_y == 0 && raw->acc_z == 0);
        bool all_ff    = (raw->acc_x == -1 && raw->acc_y == -1 && raw->acc_z == -1);
        if (!zero_tail && !all_zero && !all_ff)
        {
            return ESP_OK;
        }

        vTaskDelay(pdMS_TO_TICKS(2));
    }

    return ESP_ERR_INVALID_RESPONSE;
}

/**
 * @brief       读取 MPU6050 数据并换算成物理量
 */
esp_err_t mpu6050_read(mpu6050_data_t *data)
{
    esp_err_t ret;
    mpu6050_raw_data_t raw = {0};

    if (data == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    ret = mpu6050_read_raw(&raw);
    if (ret != ESP_OK)
    {
        return ret;
    }

    data->acc_x  = (float)raw.acc_x / MPU6050_ACCEL_LSB_PER_G;
    data->acc_y  = (float)raw.acc_y / MPU6050_ACCEL_LSB_PER_G;
    data->acc_z  = (float)raw.acc_z / MPU6050_ACCEL_LSB_PER_G;
    data->gyro_x = (float)raw.gyro_x / MPU6050_GYRO_LSB_PER_DPS;
    data->gyro_y = (float)raw.gyro_y / MPU6050_GYRO_LSB_PER_DPS;
    data->gyro_z = (float)raw.gyro_z / MPU6050_GYRO_LSB_PER_DPS;

    if (mpu6050_id == MPU6050_ID_MPU6050)
    {
        data->temperature = (float)raw.temperature / 340.0f + 36.53f;   /* MPU6050 */
    }
    else
    {
        data->temperature = (float)raw.temperature / 333.87f + 21.0f;   /* MPU6500/9250 */
    }

    return ESP_OK;
}

uint8_t mpu6050_get_addr(void)
{
    return s_mpu6050_addr;
}
