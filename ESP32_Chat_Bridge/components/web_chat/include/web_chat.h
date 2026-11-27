#pragma once
#include "esp_err.h"
/**
 * @brief 启动 HTTP 页面及消息接口。
 * @note 调用前需启动消息路由器和 Wi-Fi 链路。
 */
esp_err_t web_chat_start(void);
