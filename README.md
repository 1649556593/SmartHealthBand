# SmartHealthBand

**ESP32-S3 健康手环原型** · ESP-IDF · FreeRTOS · LVGL

基于 DNESP32S3（ESP32-S3 N16R8）与 4.3 英寸 RGB 电容触摸屏的嵌入式健康界面项目。工程将板级驱动、后台服务、线程安全数据层和六页面 UI 分开，便于逐步接入真实传感器。当前仍是开发板原型，界面中的部分健康数据由演示逻辑生成。

## 项目状态

| 模块 | 当前状态 | 代码依据 |
| --- | --- | --- |
| RGB 屏、GT9xxx 触摸、六页面 LVGL 界面 | 已实现；原 README 记录上板验证 | `components/BSP/RGBLCD/`、`TOUCH/`、`main/APP/ui/` |
| LEDC 呼吸灯 | 已实现；原 README 记录上板验证 | `components/BSP/LED/`、`main/service/led_service.c` |
| MPU6050 采样与计步 | 已接入服务；原 README 记录上板验证 | `components/BSP/MPU6050/`、`PEDOMETER/`、`main/service/step_service.c` |
| TMP117 温度 | 驱动和 1 Hz 服务已接入启动流程；实际读数取决于传感器在线状态 | `components/BSP/TMP117/`、`main/service/temp_service.c`、`main/main.c` |
| MAX30102 心率与血氧 | 仅有 UI 和数据接口；当前测量结果由演示数据生成 | `main/APP/ui/app_data.c`、`ui_page_hr.c` |
| 久坐提醒 | UI/数据状态逻辑已实现；当前计时可由演示数据驱动 | `app_data.c`、`ui_page_sedentary.c` |
| 震动马达 | 尚未接入硬件驱动；设置页中的震动强度是数据项 | `app_data.c`、`ui_page_settings.c` |
| NVS 设置持久化 | 已初始化 NVS，设置项持久化仍待完成 | `main/main.c` |

TMP117 已有驱动与服务，不能再称作“仅预留”；但源码不能证明在所有板卡上测温成功。MAX30102 和震动马达则不能作为已完成硬件功能展示。

## 架构

```mermaid
flowchart LR
    A[ESP32-S3 外设<br/>I2C / LEDC / RGB LCD] --> B[BSP 驱动与计步算法]
    B --> C[FreeRTOS 服务<br/>LED / 计步 / 温度]
    C --> D[app_data<br/>互斥锁、快照、变更标志]
    D --> E[LVGL 8 UI<br/>表盘 / 运动 / 心率血氧 / 体温 / 久坐 / 设置]
    F[演示数据<br/>未接硬件的模块] --> D
```

`main/main.c` 初始化 NVS、I2C 总线和数据层，再启动后台服务与 UI。传感器服务单向写入 `app_data`，界面读取快照，不直接访问驱动。`BOARD_HEADLESS_MPU_IO4_IO5` 可切换无屏调试路径。

## 功能与技术

- **屏幕交互**：LVGL 8.4 界面、GT9xxx 触摸、表盘与五个功能页，含主题、字库和弹窗组件。
- **运动数据**：MPU6050 以 50 Hz 采样，计步服务更新步数与步频；距离与热量由经验公式估算。
- **温度数据**：TMP117 经共享 I2C 总线读取，由独立服务更新数据层；设备缺席时会重试。界面不应把演示值当成真实测量值。
- **任务隔离**：FreeRTOS 后台任务负责采样与 LED 效果，LVGL 只处理显示和交互。
- **线程安全数据桥**：`app_data` 用互斥锁和快照隔离传感器写入与 UI 读取，并用变更标志触发界面更新。

技术栈：**ESP32-S3、ESP-IDF v5.3.5、FreeRTOS、LVGL 8.4、C、CMake**。版本来自仓库配置及原有文档；迁移到其他版本时应重新编译验证。

## 目录结构

```text
SmartHealthBand/
├── components/BSP/
│   ├── MYIIC/、XL9555/         # I2C 总线与 IO 扩展
│   ├── RGBLCD/、TOUCH/         # 显示与触摸
│   ├── LED/、MPU6050/          # LED 与惯性传感器
│   ├── PEDOMETER/              # 计步算法
│   └── TMP117/                 # 温度传感器驱动
├── main/
│   ├── main.c                  # 初始化与服务启动
│   ├── service/                # LED、计步、温度服务
│   └── APP/
│       ├── lvgl_demo.c         # LVGL 显示与触摸适配
│       └── ui/                 # 六页面、弹窗、主题、app_data
├── tools/                      # ESP-IDF 环境与素材生成脚本
├── docs/                       # 开发记录与分工
└── sdkconfig                   # 当前板卡配置
```

## 硬件与运行

默认目标为 DNESP32S3（ESP32-S3 N16R8）及 4.3 英寸 RGB 触摸屏。MPU6050 与 TMP117 使用共享 I2C1 总线，接线与地址请以 `components/BSP/MYIIC/`、各传感器驱动及实际板卡为准。未接入 TMP117 时，服务会重试，不能将界面上的温度数字视作有效测量结果。

安装 ESP-IDF v5.3.5 并进入已配置的环境后，在仓库根目录执行：

```bash
idf.py build
idf.py -p <串口号> flash monitor
```

Windows 可使用仓库的 `tools/idf.cmd` 进入项目原先配置的 ESP-IDF 环境。修改目标芯片或 `sdkconfig` 前先备份当前配置；具体串口号按设备管理器或系统枚举结果填写。若新增中文字符，可运行 `python tools/gen_font.py` 更新字库后再编译。

## 开发路线与限制

1. 接入 MAX30102 采集与信号质量评估，替换心率、血氧演示数据，并做实物校准。
2. 接入震动马达驱动，把久坐弹窗与真实提醒动作连接起来。
3. 将设置项写入 NVS，并补充断电恢复验证。
4. 区分真实测量、传感器离线与演示数据状态，避免 UI 混淆来源。

当前项目不是医疗设备；心率、血氧演示值和经验估算的运动数据不应用于健康决策。

## 项目画面

仓库尚无可直接引用的授权截图。可在此补充实物照片、表盘、运动页和温度页截图，并标注硬件版本与数据来源。

## 致谢与许可

感谢 ESP-IDF、FreeRTOS、LVGL 及相关开发板与传感器资料的维护者。仓库包含第三方 BSP 代码，复用时应核查各文件的版权声明。根目录当前没有统一 `LICENSE` 文件；在维护者明确授权前，请勿推定整个项目采用某种开源许可证。
