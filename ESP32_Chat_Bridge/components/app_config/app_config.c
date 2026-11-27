/**
 * @file app_config.c
 * @brief 应用参数：Wi-Fi 热点名称、密码、信道及连接容量。
 */

#include "app_config.h"

static const app_config_t config = {
    .wifi_ssid = "ESP32-Lab",
    .wifi_password = "esp32test",
    .wifi_channel = 1,
    .wifi_max_clients = 5,
};

const app_config_t *app_config_get(void)
{
    return &config;
}
