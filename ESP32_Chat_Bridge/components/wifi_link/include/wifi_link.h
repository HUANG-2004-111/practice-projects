#pragma once
#include <stdint.h>
#include "esp_err.h"

/** @brief 按应用配置启动 SoftAP、DHCP 及连接事件处理。 */
esp_err_t wifi_link_start(void);

/** @brief 获取已关联热点的设备数；查询失败时返回 0。 */
uint8_t wifi_link_client_count(void);
