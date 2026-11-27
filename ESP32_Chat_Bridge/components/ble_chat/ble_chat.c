/**
 * @file ble_chat.c
 * @brief BLE 通信：NUS 服务、连接管理、接收写入及分片通知发送。
 */

#include "ble_chat.h"

#include <stdbool.h>
#include <string.h>
#include "sdkconfig.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"
#include "message_router.h"

#define BLE_CHAT_MAX_CONNECTIONS 2
#define BLE_CHAT_TX_QUEUE_LENGTH 8
#define BLE_CHAT_NOTIFY_ATTEMPTS 3

_Static_assert(CONFIG_BT_NIMBLE_MAX_CONNECTIONS >= BLE_CHAT_MAX_CONNECTIONS,
               "NimBLE must support two connections");

static const char *TAG = "ble_chat";

typedef struct {
    uint16_t handle;
    uint16_t mtu;
    uint32_t generation;
    bool used;
    bool notify;
} peer_t;

typedef struct {
    size_t length;
    char text[BLE_CHAT_TX_MAX_BYTES + 1];
} tx_item_t;

static peer_t s_peers[BLE_CHAT_MAX_CONNECTIONS];
static portMUX_TYPE s_peer_lock = portMUX_INITIALIZER_UNLOCKED;
static QueueHandle_t s_tx_queue;
static uint16_t s_tx_value_handle;
static uint8_t s_own_addr_type;
static bool s_started;
static bool s_synced;
static uint32_t s_generation;
static struct ble_npl_callout s_adv_retry;

// NimBLE 的 128 位 UUID 初始化数组采用小端字节序。
static const ble_uuid128_t s_service_uuid = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_rx_uuid = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t s_tx_uuid = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static int gap_event(struct ble_gap_event *event, void *arg);
static void start_advertising(void);

uint8_t ble_chat_connection_count(void)
{
    uint8_t count = 0;
    portENTER_CRITICAL(&s_peer_lock);
    for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
        count += s_peers[i].used;
    }
    portEXIT_CRITICAL(&s_peer_lock);
    return count;
}

static bool peer_still_subscribed(const peer_t *peer)
{
    bool found = false;
    portENTER_CRITICAL(&s_peer_lock);
    for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
        if (s_peers[i].used && s_peers[i].notify &&
            s_peers[i].handle == peer->handle &&
            s_peers[i].generation == peer->generation) {
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&s_peer_lock);
    return found;
}

static int gatt_access(uint16_t conn_handle, uint16_t attr_handle,
                       struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR ||
        ble_uuid_cmp(ctxt->chr->uuid, &s_rx_uuid.u) != 0) {
        return BLE_ATT_ERR_READ_NOT_PERMITTED;
    }

    const uint16_t length = OS_MBUF_PKTLEN(ctxt->om);
    if (length == 0 || length > BLE_CHAT_RX_MAX_BYTES) {
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    }
    char text[BLE_CHAT_RX_MAX_BYTES + 1];
    if (ble_hs_mbuf_to_flat(ctxt->om, text, BLE_CHAT_RX_MAX_BYTES, NULL) != 0) {
        return BLE_ATT_ERR_UNLIKELY;
    }
    if (memchr(text, '\0', length) != NULL) {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
    text[length] = '\0';

    // 每次 GATT Write 提交一条消息，由路由器统一校验和异步转发。
    // BLE host 回调仅执行非阻塞入队，避免阻塞协议栈。
    esp_err_t err = message_router_submit(MESSAGE_SOURCE_BLE, conn_handle,
                                           "BLE", text, length, NULL);
    if (err == ESP_ERR_INVALID_ARG || err == ESP_ERR_INVALID_SIZE) {
        return BLE_ATT_ERR_VALUE_NOT_ALLOWED;
    }
    return err == ESP_OK ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def s_services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &s_service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                .uuid = &s_rx_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &s_tx_uuid.u,
                .access_cb = gatt_access,
                .flags = BLE_GATT_CHR_F_NOTIFY,
                .val_handle = &s_tx_value_handle,
            },
            {0},
        },
    },
    {0},
};

static void advertise_retry(struct ble_npl_event *event)
{
    start_advertising();
}

static void start_advertising(void)
{
    if (!s_synced || ble_chat_connection_count() >= BLE_CHAT_MAX_CONNECTIONS ||
        ble_gap_adv_active()) {
        return;
    }

    // 广播包携带服务 UUID，扫描响应携带完整设备名，分别满足 31 字节限制。
    struct ble_hs_adv_fields fields = {0};
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = &s_service_uuid;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    if (rc == 0) {
        struct ble_hs_adv_fields response = {0};
        response.name = (const uint8_t *)BLE_CHAT_DEVICE_NAME;
        response.name_len = strlen(BLE_CHAT_DEVICE_NAME);
        response.name_is_complete = 1;
        rc = ble_gap_adv_rsp_set_fields(&response);
    }
    if (rc == 0) {
        struct ble_gap_adv_params params = {0};
        params.conn_mode = BLE_GAP_CONN_MODE_UND;
        params.disc_mode = BLE_GAP_DISC_MODE_GEN;
        rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                               &params, gap_event, NULL);
    }
    if (rc != 0) {
        ESP_LOGW(TAG, "Advertising failed (%d), retrying in 1 second", rc);
        ble_npl_callout_reset(&s_adv_retry, ble_npl_time_ms_to_ticks32(1000));
    }
}

static int gap_event(struct ble_gap_event *event, void *arg)
{
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            portENTER_CRITICAL(&s_peer_lock);
            for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
                if (!s_peers[i].used) {
                    s_peers[i] = (peer_t) {
                        .handle = event->connect.conn_handle,
                        .mtu = 23,
                        .generation = ++s_generation,
                        .used = true,
                    };
                    break;
                }
            }
            portEXIT_CRITICAL(&s_peer_lock);
            ESP_LOGI(TAG, "BLE connected, handle=%u; enable TX notifications",
                     event->connect.conn_handle);
        } else {
            ESP_LOGW(TAG, "BLE connect failed, status=%d", event->connect.status);
        }
        // 连接数未达到容量上限时继续广播，允许后续客户端连接。
        start_advertising();
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        portENTER_CRITICAL(&s_peer_lock);
        for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
            if (s_peers[i].used &&
                s_peers[i].handle == event->disconnect.conn.conn_handle) {
                memset(&s_peers[i], 0, sizeof(s_peers[i]));
            }
        }
        portEXIT_CRITICAL(&s_peer_lock);
        ESP_LOGI(TAG, "BLE disconnected, reason=%d", event->disconnect.reason);
        start_advertising();
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_tx_value_handle) {
            portENTER_CRITICAL(&s_peer_lock);
            for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
                if (s_peers[i].used && s_peers[i].handle == event->subscribe.conn_handle) {
                    s_peers[i].notify = event->subscribe.cur_notify;
                }
            }
            portEXIT_CRITICAL(&s_peer_lock);
            ESP_LOGI(TAG, "BLE handle=%u, notifications=%s",
                     event->subscribe.conn_handle,
                     event->subscribe.cur_notify ? "on" : "off");
        }
        break;
    case BLE_GAP_EVENT_MTU:
        portENTER_CRITICAL(&s_peer_lock);
        for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
            if (s_peers[i].used && s_peers[i].handle == event->mtu.conn_handle) {
                s_peers[i].mtu = event->mtu.value;
            }
        }
        portEXIT_CRITICAL(&s_peer_lock);
        ESP_LOGI(TAG, "BLE handle=%u, MTU=%u", event->mtu.conn_handle, event->mtu.value);
        break;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        start_advertising();
        break;
    default:
        break;
    }
    return 0;
}

// 按 UTF-8 字符边界确定分片长度，保证每个通知片段均为完整编码。
static size_t utf8_chunk_length(const char *text, size_t remaining, size_t capacity)
{
    size_t count = remaining < capacity ? remaining : capacity;
    if (count < remaining) {
        while (count > 0 && ((uint8_t)text[count] & 0xc0) == 0x80) {
            count--;
        }
    }
    return count;
}

static void tx_task(void *arg)
{
    tx_item_t item;
    for (;;) {
        xQueueReceive(s_tx_queue, &item, portMAX_DELAY);
        peer_t peers[BLE_CHAT_MAX_CONNECTIONS];
        portENTER_CRITICAL(&s_peer_lock);
        memcpy(peers, s_peers, sizeof(peers));
        portEXIT_CRITICAL(&s_peer_lock);

        for (size_t i = 0; i < BLE_CHAT_MAX_CONNECTIONS; i++) {
            if (!peers[i].used || !peers[i].notify) {
                continue;
            }
            size_t offset = 0;
            const size_t capacity = peers[i].mtu > 3 ? peers[i].mtu - 3 : 20;
            while (offset < item.length && peer_still_subscribed(&peers[i])) {
                size_t count = utf8_chunk_length(item.text + offset,
                                                 item.length - offset, capacity);
                if (count == 0) {
                    break;
                }
                int rc = BLE_HS_ENOMEM;
                for (int attempt = 0; attempt < BLE_CHAT_NOTIFY_ATTEMPTS; attempt++) {
                    if (!peer_still_subscribed(&peers[i])) {
                        rc = BLE_HS_ENOTCONN;
                        break;
                    }
                    struct os_mbuf *buffer = ble_hs_mbuf_from_flat(item.text + offset, count);
                    // notify_custom 在成功和失败路径均接管 mbuf 所有权，调用后不得释放。
                    rc = buffer ? ble_gatts_notify_custom(peers[i].handle,
                                                         s_tx_value_handle, buffer)
                                : BLE_HS_ENOMEM;
                    if (rc == 0 || (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY &&
                                    rc != BLE_HS_ENOMEM_EVT)) {
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(15));
                }
                if (rc != 0) {
                    ESP_LOGW(TAG, "BLE notify stopped, handle=%u error=%d; web history remains available",
                             peers[i].handle, rc);
                    break;
                }
                offset += count;
                // 延时至少一个 tick，避免 100 Hz 配置下 5 ms 转换为零而持续占用 CPU。
                vTaskDelay(1);
            }
        }
    }
}

static void on_reset(int reason)
{
    s_synced = false;
    portENTER_CRITICAL(&s_peer_lock);
    memset(s_peers, 0, sizeof(s_peers));
    portEXIT_CRITICAL(&s_peer_lock);
    ESP_LOGW(TAG, "BLE host reset, reason=%d", reason);
}

static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc == 0) {
        rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "Cannot initialize BLE address: %d", rc);
        return;
    }
    s_synced = true;
    start_advertising();
    ESP_LOGI(TAG, "BLE ready: %s (NUS RX write / TX notify)", BLE_CHAT_DEVICE_NAME);
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_chat_start(void)
{
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    s_tx_queue = xQueueCreate(BLE_CHAT_TX_QUEUE_LENGTH, sizeof(tx_item_t));
    if (s_tx_queue == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        vQueueDelete(s_tx_queue);
        s_tx_queue = NULL;
        return err;
    }
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_NO_INPUT_OUTPUT;
    ble_hs_cfg.sm_bonding = 0;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_svc_gap_device_name_set(BLE_CHAT_DEVICE_NAME);
    if (rc == 0) {
        rc = ble_gatts_count_cfg(s_services);
    }
    if (rc == 0) {
        rc = ble_gatts_add_svcs(s_services);
    }
    if (rc == 0) {
        rc = ble_att_set_preferred_mtu(185);
    }
    if (rc != 0) {
        ESP_LOGE(TAG, "BLE GATT initialization failed: %d", rc);
        nimble_port_deinit();
        vQueueDelete(s_tx_queue);
        s_tx_queue = NULL;
        return ESP_FAIL;
    }
    ble_npl_callout_init(&s_adv_retry, nimble_port_get_dflt_eventq(), advertise_retry, NULL);
    if (xTaskCreate(tx_task, "ble_chat_tx", 4096, NULL, 4, NULL) != pdPASS) {
        ble_npl_callout_deinit(&s_adv_retry);
        nimble_port_deinit();
        vQueueDelete(s_tx_queue);
        s_tx_queue = NULL;
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    nimble_port_freertos_init(host_task);
    return ESP_OK;
}

esp_err_t ble_chat_send_text(const char *text, size_t len)
{
    if (!s_started || s_tx_queue == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (text == NULL || len == 0 || len > BLE_CHAT_TX_MAX_BYTES) {
        return ESP_ERR_INVALID_ARG;
    }
    tx_item_t item = {.length = len};
    memcpy(item.text, text, len);
    if (item.text[len - 1] != '\n') {
        item.text[item.length++] = '\n';
    }
    return xQueueSend(s_tx_queue, &item, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}
