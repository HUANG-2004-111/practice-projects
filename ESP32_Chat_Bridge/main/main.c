#include "esp_err.h"
#include "chat_app.h"

/** @brief ESP-IDF 应用入口，启动消息中转服务。 */
void app_main(void)
{
    ESP_ERROR_CHECK(chat_app_start());
}
