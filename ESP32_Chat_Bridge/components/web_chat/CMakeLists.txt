idf_component_register(SRCS "web_chat.c" INCLUDE_DIRS "include"
    REQUIRES message_router wifi_link ble_chat esp_http_server esp_timer json
    EMBED_TXTFILES "assets/index.html")
