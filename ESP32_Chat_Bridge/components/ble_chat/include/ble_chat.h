#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_CHAT_DEVICE_NAME "ESP32-Chat"
#define BLE_CHAT_RX_MAX_BYTES CHAT_TEXT_MAX_BYTES
#define BLE_CHAT_TX_MAX_BYTES 384

/**
 * @brief 启动 NimBLE 及 Nordic UART Service，调用前需初始化 NVS 和消息路由器。
 * @note Service: 6e400001-b5a3-f393-e0a9-e50e24dcca9e
 *       RX Write: 6e400002-b5a3-f393-e0a9-e50e24dcca9e
 *       TX Notify: 6e400003-b5a3-f393-e0a9-e50e24dcca9e
 */
esp_err_t ble_chat_start(void);

/**
 * @brief 将 UTF-8 文本加入 BLE 广播队列，不等待无线发送完成。
 * @note 发送任务向已订阅 TX 的连接推送通知，追加换行并按实际 MTU 分片。
 *       客户端需按顺序拼接分片。
 * @return ESP_OK 表示入队成功，ESP_ERR_TIMEOUT 表示本地发送队列已满。
 */
esp_err_t ble_chat_send_text(const char *text, size_t len);

/** @brief 获取当前有效 BLE 连接数，包括尚未订阅 TX 的连接。 */
uint8_t ble_chat_connection_count(void);

#ifdef __cplusplus
}
#endif
