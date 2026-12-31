set(BOARD_SRC "")

if(CONFIG_CONTROLLER_BOARD_V4REVB)
    list(APPEND BOARD_SRC "src/v4revB.cpp")
endif()

# Default to v4revB when no board option is configured yet (e.g. fresh sdkconfig).
if(NOT BOARD_SRC)
    list(APPEND BOARD_SRC "src/v4revB.cpp")
endif()

idf_component_register(
    SRCS
        ${BOARD_SRC}
        "src/victron_ble.cpp"
    INCLUDE_DIRS
        "include"
    PRIV_INCLUDE_DIRS
        "src"
    PRIV_REQUIRES
        esp_adc
        bt
        nvs_flash
        mbedtls
        wifi_manager
)
