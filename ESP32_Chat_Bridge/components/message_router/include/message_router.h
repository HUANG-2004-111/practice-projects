#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "app_config.h"

/** @brief 消息入口类型。 */
typedef enum {
    MESSAGE_SOURCE_WIFI = 0,
    MESSAGE_SOURCE_BLE = 1,
    MESSAGE_SOURCE_CONSOLE = 2,
} message_source_t;

/** @brief 统一消息记录，文本与昵称均使用 UTF-8 编码。 */
typedef struct {
    uint32_t id;
    message_source_t source;
    uint32_t peer_id;
    int64_t uptime_ms;
    char name[CHAT_NAME_MAX_BYTES + 1];
    char text[CHAT_TEXT_MAX_BYTES + 1];
} chat_message_t;

/** @brief 按编号递增排列的历史快照，gap 表示游标之前的部分记录已被覆盖。 */
typedef struct {
    size_t count;
    uint32_t oldest_id;
    uint32_t latest_id;
    bool gap;
    chat_message_t messages[CHAT_HISTORY_CAPACITY];
} message_snapshot_t;

typedef void (*message_listener_t)(const chat_message_t *message, void *context);

/** @brief 初始化队列、历史缓冲区及处理任务；listener 在处理任务中调用。 */
esp_err_t message_router_start(message_listener_t listener, void *context);

/**
 * @brief 校验并提交来自 Wi-Fi、BLE 或串口的消息。
 * @param length 正文字节数，不包含字符串结束符。
 * @param message_id 成功入队后的编号输出，可为 NULL。
 * @return ESP_OK 表示入队成功，ESP_ERR_TIMEOUT 表示队列已满。
 * @note 函数复制输入数据；入队成功不表示对端已接收或已读。
 */
esp_err_t message_router_submit(message_source_t source, uint32_t peer_id,
                               const char *name, const char *text,
                               size_t length, uint32_t *message_id);
/** @brief 获取 after_id 之后的历史记录；游标超出当前最新编号时返回全部历史。 */
esp_err_t message_router_snapshot(uint32_t after_id, message_snapshot_t *result);

/** @brief 返回消息入口的静态显示名称。 */
const char *message_source_name(message_source_t source);

/** @brief 校验 UTF-8 并拒绝控制字符；multiline 为 true 时允许 CR、LF 和 TAB。 */
bool chat_text_is_valid(const char *text, size_t length, bool multiline);
