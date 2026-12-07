# SmartHealthBand

**ESP32-S3 智能健康手环原型** · ESP-IDF / FreeRTOS / LVGL

SmartHealthBand 是基于 DNESP32S3（ESP32-S3 N16R8）和 4.3 英寸 RGB 触摸屏开发的健康手环界面与传感器原型。项目已实现六页面交互、呼吸灯、运动计步和温度采集服务，并将硬件采样与 UI 分层，方便继续接入心率、血氧等模块。

## 项目做了什么

- **搭建可交互的健康界面**：LVGL 表盘、运动、心率血氧、体温、久坐与设置六个页面，配有触摸输入、主题、字库和弹窗。
- **采集运动数据**：MPU6050 由后台服务以 50 Hz 采样，计步算法更新步数和步频；距离与热量根据步数估算。
- **读取温度传感器**：TMP117 驱动与 1 Hz 温度服务已接入启动流程；服务将读数写入数据层，设备离线时重试。
- **驱动呼吸灯**：LEDC PWM 与独立服务运行灯光效果，不阻塞界面刷新。
- **隔离硬件和界面**：FreeRTOS 服务负责传感器与业务调度，`app_data` 用互斥锁、快照和变更标志将数据传给 LVGL 页面。

心率血氧页面目前展示演示数据，**MAX30102 尚未接入采集服务**。设置页有震动强度选项，但**震动马达驱动尚未实现**。TMP117 已有驱动和服务，实际测量仍以传感器在线状态及实物接线为准。

## 系统架构

```mermaid
flowchart LR
    A[ESP32-S3 外设<br/>I2C、LEDC、RGB LCD] --> B[BSP 驱动层<br/>触摸、MPU6050、TMP117、LED]
    B --> C[FreeRTOS 服务层<br/>计步、温度、呼吸灯]
    C --> D[app_data<br/>互斥快照与更新标志]
    D --> E[LVGL 应用层<br/>六页面与弹窗]
    F[未接硬件模块的演示数据] --> D
```

启动时，`main/main.c` 初始化 NVS、I2C 总线、IO 扩展与数据桥，再启动 LED、计步、温度服务和 UI。BSP 管设备通信，`main/service/` 管任务与采样，`app_data` 管跨任务数据，`main/APP/ui/` 管显示和交互。

## 功能状态

| 功能 | 当前实现 |
| --- | --- |
| RGB 屏与 GT9xxx 触摸、六页面 UI | 已实现；原仓库文档记录上板验证 |
| LEDC 呼吸灯 | 已接入独立服务 |
| MPU6050 运动采样与计步 | 已接入 50 Hz 服务 |
| TMP117 温度 | 驱动与服务已接入，需传感器在线才有真实读数 |
| MAX30102 心率血氧 | UI、数据接口和演示流程已做；真实采集待接入 |
| 久坐提醒 | 页面、状态与弹窗逻辑已做；目前可由演示计时驱动 |
| 震动马达、设置持久化 | 震动设置项与 NVS 初始化已做；驱动和持久化待完成 |

## 技术栈与目录

ESP32-S3 · ESP-IDF v5.3.5 · FreeRTOS · LVGL 8.4 · C · CMake

```text
SmartHealthBand/
├── components/BSP/
│   ├── MYIIC/、XL9555/         # I2C 总线与 IO 扩展
│   ├── RGBLCD/、TOUCH/         # 屏幕与触摸
│   ├── MPU6050/、PEDOMETER/    # 运动采样与计步算法
│   ├── TMP117/                 # 温度传感器驱动
│   └── LED/                    # LEDC 呼吸灯驱动
├── main/
│   ├── main.c                  # 系统初始化与服务启动
│   ├── service/                # LED、计步、温度服务
│   └── APP/
│       ├── lvgl_demo.c         # LVGL 显示与输入适配
│       └── ui/                 # 六页面、弹窗、主题与 app_data
├── tools/                      # ESP-IDF 环境和素材生成脚本
└── sdkconfig                   # 当前开发板配置
```

## 编译与烧录

工程针对 DNESP32S3 N16R8 与 4.3 英寸 RGB 屏配置。安装 ESP-IDF v5.3.5 后，在项目根目录执行：

```bash
idf.py build
idf.py -p <串口号> flash monitor
```

Windows 用户可先运行仓库的 `tools/idf.cmd` 进入原项目配置的 ESP-IDF 环境。MPU6050 和 TMP117 使用共享 I2C1；传感器接线与地址请核对 `components/BSP/MYIIC/` 和对应驱动。`BOARD_HEADLESS_MPU_IO4_IO5` 提供无屏调试路径。

## 下一步

接入 MAX30102 实际采集与信号质量判断；实现震动马达提醒；将设置写入 NVS；在 UI 中明确标出真实测量、离线和演示数据状态。当前工程为开发板原型，不用于医疗诊断。

## 项目画面与许可

可在此补充获得使用授权的实物照片与表盘、运动、温度页面截图。感谢 ESP-IDF、FreeRTOS、LVGL 及开发板资料的维护者。仓库暂无统一 `LICENSE` 文件，复用工程及第三方 BSP 代码前请核对各文件版权声明并联系维护者。
