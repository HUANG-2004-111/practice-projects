idf_component_register(SRCS "usb_console.c" INCLUDE_DIRS "include"
    REQUIRES message_router esp_driver_uart)
