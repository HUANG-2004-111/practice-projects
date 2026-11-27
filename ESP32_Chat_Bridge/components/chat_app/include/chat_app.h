#pragma once
#include "esp_err.h"

/**
 * @brief 启动消息中转应用，仅在 app_main 中调用一次。
 * @return ESP_OK 表示全部模块启动成功；否则返回首个初始化错误。
 */
esp_err_t chat_app_start(void);
