# 实践工程

本科阶段的软硬件实践工程整理，涵盖基于 STM32 + OpenMV 的视觉云台控制工程、ESP32 最小系统板硬件设计以及 ESP32 多端消息中转工程，包含完整源码、硬件工程文件与实物演示。

## 工程列表

| 工程 | 硬件平台 | 主要内容 |
|------|----------|----------|
| [ESP32 最小系统板](ESP32_Minimal_Board/) | ESP32-WROOM-32E（嘉立创 EDA 专业版） | Type-C + AMS1117 供电、CH340C + SS8050 一键自动下载、I2C OLED 接口与双层 PCB（天线净空、1.0 mm 电源线、双面 GND 铺铜与 DRC 核查） |
| [2025-E：视觉瞄准装置](2025-E/) | STM32F103C8T6 + OpenMV H7 Plus | 2025 年电赛 E 题基础题 2、3 问：A4 靶纸识别、串口状态机解析、分级步进与死区防抖、扫描寻靶及定时激光锁定 |
| [色块追踪云台](Color_Blob_Gimbal/) | STM32F103C8T6 + OpenMV H7 Plus | LAB 阈值识别最大绿色色块，6 字节定长串口帧下发坐标并映射驱动双轴总线舵机 |
| [ESP32 多端消息中转](ESP32_Chat_Bridge/) | ESP32（ESP-IDF / FreeRTOS） | 基于 FreeRTOS 消息队列实现 Wi-Fi 网页、BLE 与 USB 串口三端文本互通，含历史缓冲与网页测试脚本 |
| [2023-E：运动目标控制](2023-E/) | STM32F103C8T6 + OpenMV H7 Plus | 2023 年电赛 E 题基础题 2、3、4 问：矩形四角识别、相机—激光偏移换算、按键微调与四角巡边 |

## 演示与预览

### 色块追踪云台实物演示

![色块追踪云台演示](demos/color_tracking_demo.gif)

### ESP32 最小系统板 3D PCB 预览

![ESP32 最小系统板 3D 视图](ESP32_Minimal_Board/images/pcb_3d_front_iso.png)

## 开发环境

- **STM32F103C8T6**：Keil MDK 5、STM32CubeMX + STM32F10x 标准外设库（打开各子工程 `stm32/.../Project/FashionStarUartServo.uvprojx`）
- **OpenMV H7 Plus**：OpenMV IDE（运行各子工程 `openmv/*.py`，UART3 波特率 115200）
- **ESP32 固件**：ESP-IDF v5.5.6（进入 `ESP32_Chat_Bridge/` 执行 `idf.py build`）
- **硬件 PCB 设计**：嘉立创 EDA 专业版（导入 `ESP32_Minimal_Board/ESP32_Minimal_Board.epro2` 查看原理图与双层 PCB）
