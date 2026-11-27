# 色块追踪云台

基于 STM32F103C8T6 与 OpenMV H7 Plus 的色块追踪云台工程：OpenMV 提取画面中面积最大的绿色色块中心坐标，经串口发送给 STM32 解析并映射为双轴总线舵机角度。

## 实物演示

![色块追踪云台演示](../demos/color_tracking_demo.gif)

## 硬件与引脚

| 功能 | 型号 / 引脚 | 说明 |
|------|-------------|------|
| 主控 | STM32F103C8T6 | Keil MDK 5 + STM32F10x 标准外设库 |
| 视觉 | OpenMV H7 Plus | RGB565 / QVGA（320×240），UART3（P4 TX / P5 RX） |
| 舵机总线 | PA9 (TX) / PA10 (RX)，USART1 | 115200 / 8N1，Fashion Star 总线舵机（ID 0 水平、ID 1 垂直） |
| 视觉串口 | PA2 (TX) / PA3 (RX)，USART2 | 115200 / 8N1 |
| OLED | PB8 (SCL) / PB9 (SDA) | 0.96" OLED，软件 I2C |

## 通信协议

OpenMV → STM32 固定 6 字节帧：

```text
0x2C | xH xL | yH yL | 0x5B
```

- `x`（0–319）、`y`（0–239）为色块中心像素坐标（16 位大端）；未检测到色块时发送默认帧 `2C 00 00 00 00 5B`。

## 核心逻辑

- **视觉端（`openmv/green_blob_tracking.py`）**：使用绿色 LAB 阈值 `(30, 100, -128, -10, -128, 127)` 与 `area_threshold=100`、`pixels_threshold=50` 查找色块，按面积取最大连通域并发送中心坐标。
- **控制端（`stm32/User/main.c`）**：状态机收帧解析坐标后，通过 `ConvertCoordinatesToAngles()` 将相对画面中心 `(160, 120)` 的像素偏差线性映射到水平 `±90°`、垂直 `±45°` 并限幅保护，调用 `FSUS_SetServoAngle()` 驱动双轴舵机。

## 编译与运行

1. **STM32**：打开 `stm32/Project/FashionStarUartServo.uvprojx` 编译烧录。
2. **OpenMV**：用 OpenMV IDE 打开 `openmv/green_blob_tracking.py` 运行，确认 P4→PA3、P5→PA2 且共地；现场光照变化时可用 IDE 阈值编辑器微调 `green_threshold`。
