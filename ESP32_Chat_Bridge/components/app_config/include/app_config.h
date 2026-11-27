#pragma once

#include <stdint.h>

/* 消息容量配置；字符串长度均以 UTF-8 字节数计，不包含结束符。 */
#define CHAT_TEXT_MAX_BYTES 160
#define CHAT_NAME_MAX_BYTES 20
#define CHAT_HISTORY_CAPACITY 32
#define CHAT_QUEUE_CAPACITY 8

/** @brief Wi-Fi SoftAP 配置。 */
typedef struct {
    const char *wifi_ssid;
    const char *wifi_password;
    uint8_t wifi_channel;
    uint8_t wifi_max_clients;
} app_config_t;

/** @brief 获取只读应用配置，返回值在程序运行期间持续有效。 */
const app_config_t *app_config_get(void);
