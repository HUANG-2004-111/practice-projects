/**
 * @file message_router.c
 * @brief 消息路由：多入口入队、顺序编号、环形历史、日志与转发回调。
 */

#include <inttypes.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "message_router.h"

static const char *TAG = "chat";
static QueueHandle_t queue;
static SemaphoreHandle_t lock;
static chat_message_t history[CHAT_HISTORY_CAPACITY];
static size_t head;
static size_t history_count;
static uint32_t accepted_id;
static message_listener_t message_listener;
static void *listener_context;

const char *message_source_name(message_source_t source)
{
    switch (source) {
    case MESSAGE_SOURCE_WIFI: return "WiFi";
    case MESSAGE_SOURCE_BLE: return "BLE";
    case MESSAGE_SOURCE_CONSOLE: return "USB";
    default: return "Unknown";
    }
}

static void router_task(void *argument)
{
    chat_message_t message;
    while (xQueueReceive(queue, &message, portMAX_DELAY) == pdTRUE) {
        xSemaphoreTake(lock, portMAX_DELAY);
        history[head] = message;
        head = (head + 1) % CHAT_HISTORY_CAPACITY;
        if (history_count < CHAT_HISTORY_CAPACITY) {
            history_count++;
        }
        xSemaphoreGive(lock);

        ESP_LOGI(TAG, "#%" PRIu32 " [%s:%" PRIu32 "] %s: %s",
                 message.id, message_source_name(message.source), message.peer_id,
                 message.name, message.text);
        // 在互斥锁外调用监听函数，避免扩展转发逻辑阻塞历史记录访问。
        if (message_listener != NULL) {
            message_listener(&message, listener_context);
        }
    }
    vTaskDelete(NULL);
}

esp_err_t message_router_start(message_listener_t listener, void *context)
{
    if (queue != NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    lock = xSemaphoreCreateMutex();
    queue = xQueueCreate(CHAT_QUEUE_CAPACITY, sizeof(chat_message_t));
    if (lock == NULL || queue == NULL) {
        if (lock != NULL) { vSemaphoreDelete(lock); lock = NULL; }
        if (queue != NULL) { vQueueDelete(queue); queue = NULL; }
        return ESP_ERR_NO_MEM;
    }
    message_listener = listener;
    listener_context = context;
    if (xTaskCreate(router_task, "message_router", 4096, NULL, 4, NULL) != pdPASS) {
        vSemaphoreDelete(lock); lock = NULL;
        vQueueDelete(queue); queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t message_router_submit(message_source_t source, uint32_t peer_id,
                               const char *name, const char *text,
                               size_t length, uint32_t *message_id)
{
    if (queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (source < MESSAGE_SOURCE_WIFI || source > MESSAGE_SOURCE_CONSOLE ||
        length > CHAT_TEXT_MAX_BYTES || !chat_text_is_valid(text, length, true) || name == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    size_t name_length = strnlen(name, CHAT_NAME_MAX_BYTES + 1);
    if (name_length > CHAT_NAME_MAX_BYTES || !chat_text_is_valid(name, name_length, false)) {
        return ESP_ERR_INVALID_ARG;
    }
    chat_message_t message = {.source = source, .peer_id = peer_id,
                              .uptime_ms = esp_timer_get_time() / 1000};
    memcpy(message.name, name, name_length);
    memcpy(message.text, text, length);

    // 在同一互斥锁内分配编号并入队，保持多入口消息的编号顺序与处理顺序一致。
    xSemaphoreTake(lock, portMAX_DELAY);
    message.id = accepted_id + 1;
    BaseType_t sent = xQueueSend(queue, &message, 0);
    if (sent == pdTRUE) {
        accepted_id = message.id;
        if (message_id != NULL) {
            *message_id = message.id;
        }
    }
    xSemaphoreGive(lock);
    return sent == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t message_router_snapshot(uint32_t after_id, message_snapshot_t *result)
{
    if (result == NULL || lock == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    memset(result, 0, sizeof(*result));
    xSemaphoreTake(lock, portMAX_DELAY);
    if (history_count != 0) {
        size_t first = (head + CHAT_HISTORY_CAPACITY - history_count) % CHAT_HISTORY_CAPACITY;
        size_t last = (head + CHAT_HISTORY_CAPACITY - 1) % CHAT_HISTORY_CAPACITY;
        result->oldest_id = history[first].id;
        result->latest_id = history[last].id;
        result->gap = after_id != 0 && after_id < result->oldest_id - 1;
        // 客户端游标超出当前最新编号时返回全部历史，以支持设备重启后的恢复。
        bool reset = after_id > result->latest_id;
        for (size_t i = 0; i < history_count; i++) {
            const chat_message_t *message = &history[(first + i) % CHAT_HISTORY_CAPACITY];
            if (reset || message->id > after_id) {
                result->messages[result->count++] = *message;
            }
        }
    }
    xSemaphoreGive(lock);
    return ESP_OK;
}
