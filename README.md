# SmartHealthBand（ESP32-S3 智能健康手环）

基于正点原子 **DNESP32S3（ESP32-S3 N16R8）+ 4.3 寸 RGB 电容触摸屏** 的智能健康手环工程，采用 **ESP-IDF v5.3.5 + FreeRTOS + LVGL 8.4.0** 分层架构。

---

## 1. 当前已跑通功能与预留模块

| 模块 | 状态 | 位置 | 说明 |
|---|---|---|---|
| 4.3 寸 RGB 屏（800×480 `0x4384`）+ GT1158 触摸 | ✅ 已上板验证 | `components/BSP/RGBLCD/`、`TOUCH/`、`XL9555/` | 双缓存 PSRAM 刷新、无屏安全回退 |
| 呼吸灯（LEDC PWM + Gamma 校正） | ✅ 已上板验证 | `components/BSP/LED/`、`main/service/led_service.*` | 独立低优先级后台任务，不阻塞 UI |
| MPU6050 采集 + 50 Hz 计步算法 | ✅ 已上板验证 | `components/BSP/MPU6050/`、`PEDOMETER/`、`main/service/step_service.*` | 共享 `I2C1` 统一 100 kHz + 互斥锁 + 异常零帧过滤 |
| 六页面健康手环 UI + 弹窗框架 | ✅ 已上板验证 | `main/APP/lvgl_demo.*`、`main/APP/ui/` | 表盘 / 运动 / 心率血氧 / 体温 / 久坐 / 设置 + 久坐提醒弹窗 |
| 温度传感器（TMP117 / DS18B20） | 🟡 已预留 UI 与数据接口 | `app_data_set_body_temp()`、`ui_page_temp.c` | 待补 `BSP/` 驱动与 `service/` 采集任务 |
| 心率血氧（MAX30102） | 🟡 已预留 UI 与数据接口 | `app_data_set_heart_rate()`、`ui_page_hr.c` | 待补 `BSP/` 驱动与 `service/` 采集任务 |
| 震动马达 PWM + 久坐状态机 + NVS 设置 | 🟡 已预留 UI 与数据接口 | `ui_page_sedentary.c`、`ui_page_settings.c`、`ui_popup.c` | 马达震动时可调用 `step_service_mute()` 屏蔽误计步 |

---

## 2. 工程分层结构与规范

```text
SmartHealthBand/
├── CMakeLists.txt
├── partitions-16MiB.csv          # 16 MB Flash 分区表（factory 1.9 MB）
├── sdkconfig                     # ESP-IDF 5.3.5（8MB PSRAM / LVGL 128KB 堆 / 主栈 8KB）
├── components/
│   └── BSP/                      # 板级硬件驱动与纯算法层（严禁出现 lv_* API）
│       ├── MYIIC/                # I2C0(板载) + I2C1(共享总线/互斥锁/扫描) 统一管理
│       ├── XL9555/               # IO 扩展 @0x20（背光、触摸复位、KEY0~KEY3）
│       ├── LED/                  # GPIO1 LEDC-PWM 呼吸灯驱动
│       ├── RGBLCD/               # 4.3 寸 RGB 并口屏驱动
│       ├── TOUCH/                # GT9xxx 电容触摸驱动（复用 I2C1）
│       ├── MPU6050/              # MPU6050/MPU6500 六轴驱动（复用 I2C1）
│       └── PEDOMETER/            # 纯 C 计步算法（无 ESP-IDF/LVGL 依赖）
├── main/
│   ├── main.c                    # 系统总入口：NVS → 总线/XL9555 → 数据桥 → 后台服务 → UI
│   ├── service/                  # 业务与传感器服务层（严禁出现 lv_* 或直接操作 GPIO 寄存器）
│   │   ├── led_service.{h,c}     # 呼吸灯后台服务
│   │   └── step_service.{h,c}    # 50 Hz 采样 + 计步 + 同步到 app_data
│   └── APP/                      # LVGL 移植与界面层（ui/ 内严禁调用传感器/I2C 驱动）
│       ├── lvgl_demo.{h,c}       # LVGL 显示/触摸/1 ms 时基适配
│       └── ui/                   # 六页面、弹窗、主题、字库及唯一数据桥 app_data.{h,c}
├── tools/
│   ├── idf.cmd                   # 一键进入 ESP-IDF 5.3.5 命令行
│   ├── gen_font.py               # 中文字库/大数字字库生成脚本
│   └── gen_heart_img.py          # 心形位图生成脚本
└── docs/                         # 开发分工指南、团队约定与排障记录
```

**跨层约束**：
- `main/APP/ui/` 只能通过 `app_data` 读写快照，禁止直接包含传感器驱动或 `i2c_master_*`；
- `components/BSP/` 禁止包含 `lvgl.h` 或调用 `lv_*`；
- `main/service/` 负责驱动调度与算法运行，单向调用 `app_data_set_*()` 推送数据给 UI。

---

## 3. 实物硬件接线表（依据《DNESP32S3 硬件参考手册 V1.0》）

| 外设 | 开发板引脚 / 接口 | 备注 |
|---|---|---|
| 4.3 寸 RGB 屏 + 触摸 | 板载 `J1 (RGBLCD)` 排线座 | 占用 `IO4(DE)/IO5(CLK)` 等 18 脚及触摸 `IO38/39/40` |
| 板载 XL9555（背光/复位/按键） | 板载 `I2C0`（`IO41=SDA`、`IO42=SCL`） | 内部总线，未引出排针 |
| 板载呼吸灯 LED0 | `IO1` | LEDC 硬件 PWM，低电平点亮 |
| MPU6050（GY-521） | **`I2C1`：`IO38(P1-18)=SCL`、`IO39(P1-17)=SDA`** | 经面包板与触摸 `0x14` 共用，地址 `0x68/0x69`，100 kHz |
| I2C 温度/心率传感器（后续） | 并联到面包板 **`IO38(SCL)` / `IO39(SDA)`** | TMP117(`0x48`) / MAX30102(`0x57`)；若是 DS18B20 可插板载 `U4(IO0)` |
| 震动马达 PWM 控制（后续） | 推荐 **`IO13 (P5-2, SPI_MISO)`**（不插 TF 卡/SPI 屏时完全空闲） | 必须经 MOS 管/三极管驱动，严禁 GPIO 直驱 |
| 电源与稳压模块 | 开发板走 USB 供电；外设可由面包板稳压电源供 `3.3V/5V` | **两边必须 `GND` 共地，严禁把两路 `VCC` 正极直接对接** |

> 如需临时断开 RGB 屏用 `IO4/IO5` 单测 MPU6050，可将 `components/BSP/MYIIC/myiic.h` 中的 `BOARD_HEADLESS_MPU_IO4_IO5` 设为 `1`（默认 `0` 为完整带屏模式）。

---

## 4. 编译与烧录

1. 运行 `tools\idf.cmd` 进入 ESP-IDF v5.3.5 环境（不要直接用 PowerShell 跑 `export.ps1`）。
2. 编译与烧录（把 `COM7` 改为设备管理器实际端口号）：
   ```cmd
   idf.py build
   idf.py -p COM7 flash monitor
   ```
3. **注意事项**：
   - 不要运行 `idf.py set-target esp32s3`（会冲掉已配置好的 `sdkconfig`）；
   - 新增 UI 中文字符后，需先运行 `python tools/gen_font.py` 重新生成子集字库再编译。
