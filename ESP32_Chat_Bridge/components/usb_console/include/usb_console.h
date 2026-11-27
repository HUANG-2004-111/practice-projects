#pragma once
#include "esp_err.h"

/**
 * @brief 启动 UART0 输入任务，参数为 115200/8N1。
 * @note 每个 CR、LF 或 CRLF 结束的 UTF-8 文本行提交为一条消息。
 *       调用前需启动消息路由器。
 */
esp_err_t usb_console_start(void);
