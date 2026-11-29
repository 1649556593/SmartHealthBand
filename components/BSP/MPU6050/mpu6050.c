/**
 ****************************************************************************************************
 * @file        mpu6050.c
 * @author      正点原子团队(ALIENTEK)
 * @version     V1.0
 * @date        2026-11-29
 * @brief       MPU6050 六轴传感器驱动代码
 * @license     Copyright (c) 2020-2032, 广州市星翼电子科技有限公司
 ****************************************************************************************************
 * @attention
 *
 * 实验平台:正点原子 DNESP32S3 开发板
 * 接线说明:I2C1, SCL=IO38(P1 第18脚), SDA=IO39(P1 第17脚), AD0 接地(地址 0x68), VCC 接 3.3V
 * 注意:本驱动自己建立 I2C1 总线, 与 myiic_init()/xl9555_init() 使用的 I2C0(IO41/42) 互不影响
 *
 ****************************************************************************************************
 */

#include "mpu6050.h"


const char *mpu6050_tag = "mpu6050";
i2c_master_bus_handle_t mpu6050_bus_handle = NULL;  /* I2C1 总线句柄 */
i2c_master_dev_handle_t mpu6050_handle = NULL;      /* MPU6050 设备句柄 */
uint8_t mpu6050_id = 0;                             /* WHO_AM_I 读到的器件 ID */

/**
 * @brief       建立 I2C1 总线(SCL=IO38, SDA=IO39)
 * @note        触摸屏也在这条总线上; 若触摸驱动先建过总线, 这里会返回 ESP_ERR_INVALID_STATE,
 *               届时需要改为共用触摸的 myiic1_bus_handle
 * @param       无
 * @retval      ESP_OK:总线就绪; 其他:失败
 */
esp_err_t mpu6050_i2c_init(void)
{
    esp_err_t ret;
    i2c_master_bus_config_t bus_cfg = {0};

    if (mpu6050_bus_handle != NULL)             /* 已经建过, 直接返回 */
    {
        return ESP_OK;
    }

    bus_cfg.clk_source                  = I2C_CLK_SRC_DEFAULT;
    bus_cfg.i2c_port                    = MPU6050_I2C_PORT;
    bus_cfg.scl_io_num                  = MPU6050_SCL_GPIO;
    bus_cfg.sda_io_num                  = MPU6050_SDA_GPIO;
    bus_cfg.glitch_ignore_cnt           = 7;
    bus_cfg.flags.enable_internal_pullup = true;

    ret = i2c_new_master_bus(&bus_cfg, &mpu6050_bus_handle);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "create i2c1 bus failed: %s", esp_err_to_name(ret));
    }

    return ret;
}

/**
 * @brief       向 MPU6050 寄存器写入一个字节
 * @param       reg : 寄存器地址
 * @param       data: 待写入的数据
 * @retval      ESP_OK:写入成功; 其他:失败
 */
static esp_err_t mpu6050_register_write_byte(uint8_t reg, uint8_t data)
{
    uint8_t buf[2];

    buf[0] = reg;
    buf[1] = data;

    return i2c_master_transmit(mpu6050_handle, buf, sizeof(buf), MPU6050_I2C_TIMEOUT_MS);
}

/**
 * @brief       从 MPU6050 寄存器连续读取数据
 * @note        杜邦线接触不良时会偶发 NACK, 这里失败自动重试, 提高稳定性
 * @param       reg : 起始寄存器地址
 * @param       data: 读出的数据缓存
 * @param       len : 读取长度
 * @retval      ESP_OK:读取成功; 其他:失败
 */
esp_err_t mpu6050_register_read(uint8_t reg, uint8_t *data, size_t len)
{
    esp_err_t ret;
    uint8_t retry;

    if (data == NULL || len == 0)
    {
        return ESP_ERR_INVALID_ARG;
    }

    for (retry = 0; retry < MPU6050_READ_RETRY; retry++)
    {
        ret = i2c_master_transmit_receive(mpu6050_handle, &reg, 1, data, len, MPU6050_I2C_TIMEOUT_MS);
        if (ret == ESP_OK)
        {
            return ESP_OK;
        }

        vTaskDelay(pdMS_TO_TICKS(2));
    }

    return ret;
}

/**
 * @brief       把 MPU6050 挂到 IIC0 总线上
 * @param       无
 * @retval      ESP_OK:成功; 其他:失败
 */
static esp_err_t mpu6050_i2c_add_device(void)
{
    i2c_device_config_t dev_conf = {0};

    if (mpu6050_bus_handle == NULL)
    {
        ESP_LOGE(mpu6050_tag, "i2c bus not ready, call mpu6050_i2c_init() first");
        return ESP_ERR_INVALID_STATE;
    }

    if (mpu6050_handle != NULL)                 /* 已经添加过, 直接返回 */
    {
        return ESP_OK;
    }

    dev_conf.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_conf.scl_speed_hz    = MPU6050_I2C_SPEED;
    dev_conf.device_address  = MPU6050_ADDR;

    return i2c_master_bus_add_device(mpu6050_bus_handle, &dev_conf, &mpu6050_handle);
}

/**
 * @brief       初始化 MPU6050
 * @note        流程: 读 WHO_AM_I -> 复位 -> 时钟源 -> 采样率 -> DLPF -> 量程 -> 回读校验
 * @param       无
 * @retval      ESP_OK:初始化成功; 其他:失败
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

    ret = mpu6050_i2c_add_device();
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "add device failed: %s", esp_err_to_name(ret));
        return ret;
    }

    /* 1. 读器件 ID: 0x68=MPU6050, 0x70=MPU6500, 0x71=MPU9250 */
    ret = mpu6050_register_read(MPU6050_REG_WHO_AM_I, &id, 1);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "read WHO_AM_I failed: %s", esp_err_to_name(ret));
        return ret;
    }

    mpu6050_id = id;

    if (id == MPU6050_ID_MPU6050)
    {
        ESP_LOGI(mpu6050_tag, "chip: MPU6050 (WHO_AM_I=0x68)");
    }
    else if (id == MPU6050_ID_MPU6500)
    {
        ESP_LOGW(mpu6050_tag, "chip: MPU6500/6555 compatible (WHO_AM_I=0x70), not real MPU6050");
    }
    else if (id == MPU6050_ID_MPU9250)
    {
        ESP_LOGW(mpu6050_tag, "chip: MPU9250 compatible (WHO_AM_I=0x71)");
    }
    else
    {
        ESP_LOGE(mpu6050_tag, "WHO_AM_I = 0x%02X, unsupported chip", id);
        return ESP_ERR_NOT_SUPPORTED;
    }

    /* 2. 软复位, 复位后自动进入睡眠模式 */
    ret = mpu6050_register_write_byte(MPU6050_REG_PWR_MGMT_1, 0x80);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "reset failed: %s", esp_err_to_name(ret));
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(100));

    /* 3. 唤醒并选择 PLL(X 轴陀螺)作为时钟源, 比内部 RC 稳定 */
    ret = mpu6050_register_write_byte(MPU6050_REG_PWR_MGMT_1, 0x01);
    if (ret != ESP_OK)
    {
        ESP_LOGE(mpu6050_tag, "wake up failed: %s", esp_err_to_name(ret));
        return ret;
    }

    vTaskDelay(pdMS_TO_TICKS(10));

    /* 4. 采样率: 陀螺输出 1kHz, 分频 19 -> 1000 / (1 + 19) = 50Hz */
    ret = mpu6050_register_write_byte(MPU6050_REG_SMPLRT_DIV, 19);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 5. DLPF: 不同芯片的 DLPF_CFG 位置不同
     *    MPU6050 : bit5:3, DLPF_CFG=4 -> 加速度 21Hz / 陀螺 20Hz, 值为 0x20
     *    MPU6500 : bit2:0, DLPF_CFG=4 -> 约 20Hz, 值为 0x04 */
    if (mpu6050_id == MPU6050_ID_MPU6050)
    {
        ret = mpu6050_register_write_byte(MPU6050_REG_CONFIG, 4 << 3);
    }
    else
    {
        ret = mpu6050_register_write_byte(MPU6050_REG_CONFIG, 0x04);
    }

    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 6. 陀螺量程: FS_SEL = 1 (bit4:3) -> ±500 °/s */
    ret = mpu6050_register_write_byte(MPU6050_REG_GYRO_CONFIG, 1 << 3);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 7. 加速度量程: AFS_SEL = 1 (bit4:3) -> ±4 g */
    ret = mpu6050_register_write_byte(MPU6050_REG_ACCEL_CONFIG, 1 << 3);
    if (ret != ESP_OK)
    {
        return ret;
    }

    /* 8. 回读校验, 确认配置真的写进去了 */
    mpu6050_register_read(MPU6050_REG_CONFIG, &value, 1);
    if (mpu6050_id == MPU6050_ID_MPU6050)
    {
        if ((value & 0x38) != (4 << 3))
        {
            ESP_LOGE(mpu6050_tag, "CONFIG readback = 0x%02X", value);
            return ESP_FAIL;
        }
    }
    else
    {
        if ((value & 0x07) != 0x04)
        {
            ESP_LOGE(mpu6050_tag, "CONFIG readback = 0x%02X", value);
            return ESP_FAIL;
        }
    }

    mpu6050_register_read(MPU6050_REG_GYRO_CONFIG, &value, 1);
    if (value != (1 << 3))
    {
        ESP_LOGE(mpu6050_tag, "GYRO_CONFIG readback = 0x%02X", value);
        return ESP_FAIL;
    }

    mpu6050_register_read(MPU6050_REG_ACCEL_CONFIG, &value, 1);
    if (value != (1 << 3))
    {
        ESP_LOGE(mpu6050_tag, "ACCEL_CONFIG readback = 0x%02X", value);
        return ESP_FAIL;
    }

    ESP_LOGI(mpu6050_tag, "init ok, 50Hz, +-4g, +-500dps");

    return ESP_OK;
}

/**
 * @brief       读取 MPU6050 的 14 字节原始数据
 * @note        一次突发读: 加速度 6 字节 + 温度 2 字节 + 陀螺 6 字节,
 *               保证同一采样时刻的数据, 不要分 3 次读
 * @param       raw: 原始数据结构体指针
 * @retval      ESP_OK:读取成功; 其他:失败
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

    ret = mpu6050_register_read(MPU6050_REG_ACCEL_XOUT_H, buf, sizeof(buf));
    if (ret != ESP_OK)
    {
        return ret;
    }

    raw->acc_x       = (int16_t)((buf[0] << 8) | buf[1]);
    raw->acc_y       = (int16_t)((buf[2] << 8) | buf[3]);
    raw->acc_z       = (int16_t)((buf[4] << 8) | buf[5]);
    raw->temperature = (int16_t)((buf[6] << 8) | buf[7]);
    raw->gyro_x      = (int16_t)((buf[8] << 8) | buf[9]);
    raw->gyro_y      = (int16_t)((buf[10] << 8) | buf[11]);
    raw->gyro_z      = (int16_t)((buf[12] << 8) | buf[13]);

    return ESP_OK;
}

/**
 * @brief       读取 MPU6050 数据并换算成物理量
 * @param       data: 换算后的数据结构体指针
 * @retval      ESP_OK:读取成功; 其他:失败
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

    data->acc_x       = raw.acc_x / MPU6050_ACCEL_LSB_PER_G;
    data->acc_y       = raw.acc_y / MPU6050_ACCEL_LSB_PER_G;
    data->acc_z       = raw.acc_z / MPU6050_ACCEL_LSB_PER_G;
    data->gyro_x      = raw.gyro_x / MPU6050_GYRO_LSB_PER_DPS;
    data->gyro_y      = raw.gyro_y / MPU6050_GYRO_LSB_PER_DPS;
    data->gyro_z      = raw.gyro_z / MPU6050_GYRO_LSB_PER_DPS;

    /* 温度换算公式两家不同, 混用会差好几度 */
    if (mpu6050_id == MPU6050_ID_MPU6050)
    {
        data->temperature = raw.temperature / 340.0f + 36.53f;      /* MPU6050 */
    }
    else
    {
        data->temperature = raw.temperature / 333.87f + 21.0f;      /* MPU6500/9250 */
    }

    return ESP_OK;
}
