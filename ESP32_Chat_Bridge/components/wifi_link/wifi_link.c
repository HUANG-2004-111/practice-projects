/**
 * @file wifi_link.c
 * @brief Wi-Fi 链路：SoftAP、固定 IPv4 地址、DHCP 与连接状态管理。
 */

#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "app_config.h"
#include "wifi_link.h"

static const char *TAG = "wifi_link";

static void wifi_event(void *argument, esp_event_base_t base, int32_t id, void *data)
{
    if (id == WIFI_EVENT_AP_STACONNECTED) {
        ESP_LOGI(TAG, "A Wi-Fi client connected (%u total)", wifi_link_client_count());
    } else if (id == WIFI_EVENT_AP_STADISCONNECTED) {
        ESP_LOGI(TAG, "A Wi-Fi client disconnected (%u remaining)", wifi_link_client_count());
    }
}

esp_err_t wifi_link_start(void)
{
    const app_config_t *settings = app_config_get();
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif init");
    ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();
    if (ap == NULL) {
        return ESP_ERR_NO_MEM;
    }
    esp_netif_ip_info_t ip = {0};
    esp_netif_set_ip4_addr(&ip.ip, 192, 168, 4, 1);
    esp_netif_set_ip4_addr(&ip.gw, 192, 168, 4, 1);
    esp_netif_set_ip4_addr(&ip.netmask, 255, 255, 255, 0);
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_stop(ap), TAG, "stop DHCP");
    ESP_RETURN_ON_ERROR(esp_netif_set_ip_info(ap, &ip), TAG, "set AP IP");
    ESP_RETURN_ON_ERROR(esp_netif_dhcps_start(ap), TAG, "start DHCP");

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&init), TAG, "Wi-Fi init");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                  wifi_event, NULL), TAG, "register event");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "Wi-Fi RAM config");
    wifi_config_t config = {0};
    strlcpy((char *)config.ap.ssid, settings->wifi_ssid, sizeof(config.ap.ssid));
    strlcpy((char *)config.ap.password, settings->wifi_password, sizeof(config.ap.password));
    config.ap.ssid_len = strlen(settings->wifi_ssid);
    config.ap.channel = settings->wifi_channel;
    config.ap.max_connection = settings->wifi_max_clients;
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.pmf_cfg.required = false;
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "AP mode");
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &config), TAG, "AP config");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
    ESP_LOGI(TAG, "Hotspot: %s | Page: http://192.168.4.1", settings->wifi_ssid);
    return ESP_OK;
}

uint8_t wifi_link_client_count(void)
{
    wifi_sta_list_t clients;
    return esp_wifi_ap_get_sta_list(&clients) == ESP_OK ? clients.num : 0;
}
