# ESP32 多端消息中转（ESP32_Chat_Bridge）

基于 ESP32 与 ESP-IDF 的文本消息中转工程，利用 **FreeRTOS 消息队列**实现 **Wi-Fi 网页**、**BLE（蓝牙串口服务）** 与 **USB 转串口** 三端文本互通。任意一端发送的消息都会先提交到 FreeRTOS 消息队列，由路由任务按序编号并保存历史，同步给网页端、蓝牙订阅端与串口日志。

## 环境与数据流

- **平台**：经典 ESP32（ESP32-D0WDQ6，2 MB Flash），ESP-IDF v5.5.6（target `esp32`）
- **数据流**：

```text
Wi-Fi 网页（HTTP POST） ─┐
BLE 客户端（RX 写入）    ─┼─> message_router_submit() ──> 消息队列（容量 8）
USB 串口（UART0 按行）   ─┘                                     │
                                                                ▼
                                                      路由任务（message_router）
                                                        ├─ 编号并写入 32 条环形历史（供网页增量拉取）
                                                        ├─ 输出统一格式串口日志
                                                        └─ 转发到 BLE 发送队列并按 MTU 分片通知
```

## 模块结构

| 目录 | 职责 |
|------|------|
| `main/` | 应用入口，调用 `chat_app_start()` |
| `components/app_config` | 热点参数与消息/历史/队列容量配置 |
| `components/chat_app` | 按顺序启动各模块并绑定转发回调 |
| `components/message_router` | 三端消息入队、UTF-8 校验、顺序编号与 32 条环形历史 |
| `components/wifi_link` | SoftAP 热点（`ESP32-Lab`，网关 `192.168.4.1`，最多 5 台） |
| `components/web_chat` | 托管内嵌网页（`assets/index.html`）与 HTTP 消息接口 |
| `components/ble_chat` | BLE Nordic UART Service（设备名 `ESP32-Chat`，最多 2 路连接） |
| `components/usb_console` | UART0 文本行接收（115200 / 8N1）与日志打印 |

## 接口概览

- **Wi-Fi 网页**：连接热点 `ESP32-Lab`（密码 `esp32test`），访问 `http://192.168.4.1`；接口包含 `GET /`、`GET /api/messages?after=<id>`、`POST /api/message`。
- **BLE（NUS）**：Service `6e400001-...`、RX Write `6e400002-...`、TX Notify `6e400003-...`，按协商 MTU 分片发送且不截断 UTF-8 字符。
- **串口**：UART0 `115200 / 8N1`，按行（CR/LF）输入 UTF-8 文本，正文上限 160 字节、昵称上限 20 字节。

## 编译与测试

```sh
idf.py set-target esp32
idf.py build
idf.py -p <COM口> flash monitor
```

离线网页逻辑自动化测试（11/11 用例通过，覆盖多端收发、UTF-8 字节边界、环形覆盖、断线补收与重启恢复）：

```sh
node tools/test_web_chat.cjs
```
