/**
 * @file usb_console.c
 * @brief 串口输入：通过 USB 转串口接收 UTF-8 行并提交到消息路由器。
 */

#include <string.h>
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "message_router.h"
#include "usb_console.h"

static const char *TAG = "usb_chat";

static void console_task(void *argument)
{
    char line[CHAT_TEXT_MAX_BYTES + 1];
    size_t length = 0;
    bool discard = false;
    uint8_t input[32];
    while (true) {
        int n = uart_read_bytes(UART_NUM_0, input, sizeof(input), pdMS_TO_TICKS(100));
        for (int i = 0; i < n; i++) {
            uint8_t c = input[i];
            if (c == '\r' || c == '\n') {
                if (discard) {
                    ESP_LOGW(TAG, "Line discarded: maximum is %d UTF-8 bytes", CHAT_TEXT_MAX_BYTES);
                } else if (length != 0) {
                    line[length] = 0;
                    esp_err_t err = message_router_submit(MESSAGE_SOURCE_CONSOLE, 0,
                                                          "电脑USB", line, length, NULL);
                    if (err != ESP_OK) {
                        ESP_LOGW(TAG, "Message rejected: %s", esp_err_to_name(err));
                    }
                }
                length = 0;
                discard = false;
            } else if (!discard && (c == 8 || c == 127)) {
                // 退格按 UTF-8 字符边界删除，保留输入缓冲区的编码完整性。
                if (length > 0) {
                    length--;
                    while (length > 0 && ((uint8_t)line[length] & 0xc0) == 0x80) { length--; }
                }
            } else if (!discard) {
                if (length == CHAT_TEXT_MAX_BYTES) {
                    discard = true; // 丢弃超长行直至行结束，避免将尾部误识别为新消息。
                } else {
                    line[length++] = c;
                }
            }
        }
    }
}

esp_err_t usb_console_start(void)
{
    uart_config_t config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    esp_err_t err = uart_param_config(UART_NUM_0, &config);
    if (err != ESP_OK) { return err; }
    err = uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0);
    if (err != ESP_OK) { return err; }
    if (xTaskCreate(console_task, "usb_chat_rx", 3072, NULL, 3, NULL) != pdPASS) {
        uart_driver_delete(UART_NUM_0);
        return ESP_ERR_NO_MEM;
    }
    ESP_LOGI(TAG, "115200/8N1: send UTF-8 text ending in CR or LF to chat");
    return ESP_OK;
}
