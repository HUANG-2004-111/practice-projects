idf_component_register(SRCS "chat_app.c" INCLUDE_DIRS "include"
    REQUIRES app_config message_router wifi_link ble_chat web_chat usb_console nvs_flash)
