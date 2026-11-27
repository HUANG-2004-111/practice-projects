/**
 * @file web_chat.c
 * @brief 网页通信：静态页面、消息提交及增量历史查询接口。
 */

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "ble_chat.h"
#include "message_router.h"
#include "wifi_link.h"
#include "web_chat.h"

static const char *TAG = "web_chat";
extern const unsigned char index_start[] asm("_binary_index_html_start");
extern const unsigned char index_end[] asm("_binary_index_html_end");

static esp_err_t send_json(httpd_req_t *request, const char *status, cJSON *json)
{
    if (json == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    char *body = cJSON_PrintUnformatted(json);
    if (body == NULL) {
        return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Out of memory");
    }
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, "application/json; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    esp_err_t result = httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
    cJSON_free(body);
    return result;
}

static esp_err_t send_error(httpd_req_t *request, const char *status, const char *message)
{
    cJSON *json = cJSON_CreateObject();
    if (json != NULL && cJSON_AddStringToObject(json, "error", message) == NULL) {
        cJSON_Delete(json);
        json = NULL; // 分配失败时交给 send_json 返回完整的 HTTP 500。
    }
    esp_err_t result = send_json(request, status, json);
    cJSON_Delete(json);
    return result;
}

static esp_err_t page_handler(httpd_req_t *request)
{
    httpd_resp_set_type(request, "text/html; charset=utf-8");
    httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
    return httpd_resp_send(request, (const char *)index_start, index_end - index_start - 1);
}

static esp_err_t favicon_handler(httpd_req_t *request)
{
    httpd_resp_set_status(request, "204 No Content");
    return httpd_resp_send(request, NULL, 0);
}

static esp_err_t messages_handler(httpd_req_t *request)
{
    uint32_t after = 0;
    size_t query_length = httpd_req_get_url_query_len(request);
    if (query_length > 0) {
        char query[48];
        char value[16];
        if (query_length >= sizeof(query) ||
            httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
            httpd_query_key_value(query, "after", value, sizeof(value)) != ESP_OK) {
            return send_error(request, "400 Bad Request", "after 参数无效");
        }
        errno = 0;
        char *end;
        unsigned long number = strtoul(value, &end, 10);
        if (errno != 0 || value[0] < '0' || value[0] > '9' || *end != 0 || number > UINT32_MAX) {
            return send_error(request, "400 Bad Request", "after 参数无效");
        }
        after = (uint32_t)number;
    }

    // 历史快照约 7 KB，使用堆内存以控制 HTTP 任务栈占用。
    message_snapshot_t *snapshot = malloc(sizeof(*snapshot));
    if (snapshot == NULL) {
        return send_error(request, "503 Service Unavailable", "内存不足，请稍后重试");
    }
    esp_err_t err = message_router_snapshot(after, snapshot);
    if (err != ESP_OK) {
        free(snapshot);
        return send_error(request, "503 Service Unavailable", "消息服务尚未就绪");
    }
    cJSON *root = cJSON_CreateObject();
    cJSON *messages = root ? cJSON_AddArrayToObject(root, "messages") : NULL;
    bool ok = messages != NULL;
    if (ok) {
        ok = cJSON_AddNumberToObject(root, "oldest_id", snapshot->oldest_id) &&
             cJSON_AddNumberToObject(root, "latest_id", snapshot->latest_id) &&
             cJSON_AddBoolToObject(root, "gap", snapshot->gap) &&
             cJSON_AddNumberToObject(root, "uptime_seconds", esp_timer_get_time() / 1000000) &&
             cJSON_AddNumberToObject(root, "wifi_clients", wifi_link_client_count()) &&
             cJSON_AddNumberToObject(root, "ble_clients", ble_chat_connection_count());
    }
    for (size_t i = 0; ok && i < snapshot->count; i++) {
        const chat_message_t *item = &snapshot->messages[i];
        cJSON *entry = cJSON_CreateObject();
        if (entry == NULL) { ok = false; break; }
        ok = cJSON_AddNumberToObject(entry, "id", item->id) &&
             cJSON_AddStringToObject(entry, "source", message_source_name(item->source)) &&
             cJSON_AddNumberToObject(entry, "peer", item->peer_id) &&
             cJSON_AddStringToObject(entry, "name", item->name) &&
             cJSON_AddStringToObject(entry, "text", item->text) &&
             cJSON_AddNumberToObject(entry, "uptime_ms", item->uptime_ms);
        if (ok) { ok = cJSON_AddItemToArray(messages, entry); }
        if (!ok) { cJSON_Delete(entry); }
    }
    free(snapshot);
    esp_err_t result = ok ? send_json(request, "200 OK", root) :
                           send_error(request, "503 Service Unavailable", "内存不足，请稍后重试");
    cJSON_Delete(root);
    return result;
}

// cJSON 字符串使用 NUL 结尾，先拒绝 JSON 中的嵌入 NUL，避免截断正文。
static bool contains_escaped_nul(const char *body, size_t length)
{
    for (size_t i = 0; i + 1 < length; i++) {
        if (body[i] != '\\') { continue; }
        if (i + 5 < length && memcmp(body + i, "\\u0000", 6) == 0) { return true; }
        i++; // 跳过被转义的字符，双反斜杠后面的 u0000 是普通文字。
    }
    return false;
}

// 请求协议采用平面 JSON 对象。解析前限制嵌套深度，控制 cJSON 递归栈占用；
// 字符串中的括号不参与深度统计。
static bool json_nesting_is_safe(const char *body, size_t length)
{
    unsigned depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (size_t i = 0; i < length; i++) {
        char c = body[i];
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (c == '\\') {
                escaped = true;
            } else if (c == '"') {
                in_string = false;
            }
            continue;
        }
        if (c == '"') {
            in_string = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 4) { return false; }
        } else if (c == '}' || c == ']') {
            if (depth == 0) { return false; }
            depth--;
        }
    }
    return depth == 0 && !in_string;
}

static esp_err_t message_handler(httpd_req_t *request)
{
    // JSON 转义后长度可能大于正文的 UTF-8 字节数。
    if (request->content_len == 0 || request->content_len > 1536) {
        send_error(request, "413 Payload Too Large", "消息请求为空或过长");
        return ESP_FAIL; // 不保留含未读取请求体的连接。
    }
    size_t length = request->content_len;
    char *body = malloc(length + 1);
    if (body == NULL) {
        send_error(request, "503 Service Unavailable", "内存不足，请稍后重试");
        return ESP_FAIL;
    }
    size_t received = 0;
    while (received < length) {
        int n = httpd_req_recv(request, body + received, length - received);
        if (n <= 0) {
            free(body);
            if (n == HTTPD_SOCK_ERR_TIMEOUT) { httpd_resp_send_408(request); }
            return ESP_FAIL;
        }
        received += n;
    }
    body[length] = 0;
    if (memchr(body, 0, length) != NULL || contains_escaped_nul(body, length)) {
        free(body);
        return send_error(request, "400 Bad Request", "消息不能包含 NUL");
    }
    if (!json_nesting_is_safe(body, length)) {
        free(body);
        return send_error(request, "400 Bad Request", "JSON 格式无效或嵌套超过 4 层");
    }
    cJSON *json = cJSON_ParseWithLengthOpts(body, length + 1, NULL, true);
    free(body);
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(json, "name");
    const cJSON *text = cJSON_GetObjectItemCaseSensitive(json, "text");
    const cJSON *peer = cJSON_GetObjectItemCaseSensitive(json, "peer");
    if (!cJSON_IsObject(json) || !cJSON_IsString(name) || !cJSON_IsString(text) ||
        !cJSON_IsNumber(peer) || !isfinite(peer->valuedouble) ||
        peer->valuedouble < 1 || peer->valuedouble > UINT32_MAX ||
        floor(peer->valuedouble) != peer->valuedouble) {
        cJSON_Delete(json);
        return send_error(request, "400 Bad Request", "需要 name、text 和非零整数 peer");
    }
    // 在消息入队前分配确认响应，防止响应内存不足时仍提交消息。
    cJSON *reply = cJSON_CreateObject();
    cJSON *reply_id = reply ? cJSON_AddNumberToObject(reply, "id", 0) : NULL;
    if (reply_id == NULL || cJSON_AddBoolToObject(reply, "accepted", true) == NULL) {
        cJSON_Delete(reply);
        cJSON_Delete(json);
        return send_error(request, "503 Service Unavailable", "内存不足，请稍后重试");
    }
    uint32_t id = 0;
    esp_err_t err = message_router_submit(MESSAGE_SOURCE_WIFI, (uint32_t)peer->valuedouble,
                                          name->valuestring, text->valuestring,
                                          strlen(text->valuestring), &id);
    cJSON_Delete(json);
    if (err == ESP_ERR_INVALID_ARG) {
        cJSON_Delete(reply);
        return send_error(request, "400 Bad Request", "昵称最多20字节，正文1至160字节；请使用有效UTF-8文字");
    }
    if (err != ESP_OK) {
        cJSON_Delete(reply);
        return send_error(request, "503 Service Unavailable", "消息队列已满，请稍后重试");
    }
    cJSON_SetNumberValue(reply_id, id);
    esp_err_t result = send_json(request, "202 Accepted", reply);
    cJSON_Delete(reply);
    return result;
}

esp_err_t web_chat_start(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 6144;
    config.lru_purge_enable = true;
    config.recv_wait_timeout = 2;
    config.send_wait_timeout = 2;
    httpd_handle_t server = NULL;
    ESP_RETURN_ON_ERROR(httpd_start(&server, &config), TAG, "HTTP start");
    const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = page_handler},
        {.uri = "/api/messages", .method = HTTP_GET, .handler = messages_handler},
        {.uri = "/api/message", .method = HTTP_POST, .handler = message_handler},
        {.uri = "/favicon.ico", .method = HTTP_GET, .handler = favicon_handler},
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(server, &routes[i]), TAG, "HTTP route");
    }
    ESP_LOGI(TAG, "Open http://192.168.4.1 on every Wi-Fi device to chat");
    return ESP_OK;
}
