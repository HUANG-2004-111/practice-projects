/**
 * @file chat_app.c
 * @brief 应用编排：初始化通信模块，并将路由消息广播给 BLE 订阅者。
 */

#include <inttypes.h>
#include <stdio.h>
#include "esp_log.h"
#include "esp_check.h"
#include "nvs_flash.h"
#include "chat_app.h"
#include "message_router.h"
#include "wifi_link.h"
#include "ble_chat.h"
#include "web_chat.h"
#include "usb_console.h"

static const char *TAG = "chat_app";

/*
 * 路由器完成历史记录和串口日志后，调用此回调广播 BLE 消息。
 * Wi-Fi 客户端通过 HTTP 轮询读取同一份历史记录。
 */
static void forward_message(const chat_message_t *message, void *context)
{
    char text[CHAT_TEXT_MAX_BYTES + CHAT_NAME_MAX_BYTES + 80];
    int length = snprintf(text, sizeof(text), "[#%" PRIu32 " %s:%" PRIu32 "] %s: %s",
                          message->id, message_source_name(message->source), message->peer_id,
                          message->name, message->text);
    esp_err_t err = ble_chat_send_text(text, (size_t)length);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "BLE broadcast not queued: %s", esp_err_to_name(err));
    }
}

esp_err_t chat_app_start(void)
{
    // NVS 初始化失败时返回错误，由调用方处理；不自动擦除持久化数据。
    ESP_RETURN_ON_ERROR(nvs_flash_init(), TAG, "NVS init");
    ESP_RETURN_ON_ERROR(message_router_start(forward_message, NULL), TAG, "message router");
    ESP_RETURN_ON_ERROR(wifi_link_start(), TAG, "Wi-Fi");
    ESP_RETURN_ON_ERROR(ble_chat_start(), TAG, "BLE");
    ESP_RETURN_ON_ERROR(web_chat_start(), TAG, "web server");
    ESP_RETURN_ON_ERROR(usb_console_start(), TAG, "USB console");
    ESP_LOGI(TAG, "Ready: Wi-Fi / BLE / USB message bridge");
    return ESP_OK;
}
