# 2025年电赛E题：视觉瞄准装置（基础题 2、3 问）

基于 STM32F103C8T6 与 OpenMV H7 Plus 的双轴云台视觉瞄准工程：OpenMV 识别 A4 靶纸并输出中心偏差，STM32 按偏差分级步进调整总线舵机，锁定后点亮激光笔。

## 硬件与引脚

| 功能 | 型号 / 引脚 | 说明 |
|------|-------------|------|
| 主控 | STM32F103C8T6 | 72 MHz，Keil MDK 5 + 标准外设库 |
| 视觉 | OpenMV H7 Plus | RGB565 / QQVGA（160×120），UART3（P4 TX / P5 RX） |
| 舵机总线 | PA9 (TX) / PA10 (RX)，USART1 | 115200 / 8N1，Fashion Star 总线舵机（ID 0 水平、ID 1 垂直） |
| 视觉串口 | PA2 (TX) / PA3 (RX)，USART2 | 115200 / 8N1，RXNE 中断接收 |
| 激光笔 | PA6 / PA5 | PA6 推挽输出控制点亮，PA5 固定低电平 |
| OLED | PB8 (SCL) / PB9 (SDA) | 0.96" OLED，软件 I2C |
| 按键 | PA1（按键 1）/ PA0（按键 2） | 上拉输入，5 ms 消抖 |

## 通信协议

OpenMV → STM32 固定 10 字节帧：

```text
0x2D | dxH dxL | dyH dyL | num1H num1L | num2H num2L | 0x5C
```

- `dx` / `dy`：靶纸中心相对画面中心 `(77.5, 62.5)` 的像素偏差绝对值（16 位大端）。
- `num1`：水平方向码，`4` 表示目标在右，`6` 表示目标在左。
- `num2`：垂直方向码，`2` 表示目标在下，`8` 表示目标在上。
- 未检测到有效矩形时发送 `NO_RECT#\n`，STM32 状态机在下一个 `0x2D` 重新同步。

## 核心逻辑

- **视觉端（`openmv/OpenMV.py`）**：对每帧执行 `lens_corr(1.4)` 畸变校正，使用 `find_rects(threshold=150)` 结合 `magnitude() > 8000` 与长宽比 `1.3–1.6` 筛选 A4 靶标并输出偏差。
- **分级步进控制（`stm32/User/two.c`）**：
  - 偏差 `≥ 70 px`：0.35°；`48–69 px`：0.25°；`20–47 px`：0.15°；`4–19 px`：0.025°；`≤ 3 px`：死区不动作，抑制中心附近抖动。
  - 通过 `FSUS_SetServoAngle()` 下发目标角度（`interval = 0`，`power = 0`）；`2200 ms` 倒计时结束后锁定当前角度并拉高 PA6 点亮激光。
- **模式流程（`stm32/User/main.c`）**：按键 1 执行第 2 问直接瞄准；按键 2 执行第 3 问水平扫描寻靶（0°→60° 步进扫描并覆盖 30°/0°/-30°/-60°），收到有效帧即切入瞄准。

## 编译与运行

1. **STM32**：打开 `stm32/Project/FashionStarUartServo.uvprojx` 编译烧录（`usart.h` 中 USART1/USART2 使能，USART3 关闭）。
2. **OpenMV**：用 OpenMV IDE 打开 `openmv/OpenMV.py` 运行，接线 P4→PA3、P5→PA2 并共地。
