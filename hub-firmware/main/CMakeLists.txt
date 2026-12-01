set(PORTABLE ${CMAKE_CURRENT_LIST_DIR}/../portable)

set(SRCS
    main.cpp
    board/board.cpp
    core/event_bus.cpp
    core/config_store.cpp
    core/port_engine.cpp
    core/api.cpp
    devices/i2c_link.cpp
    devices/rgb_pool.cpp
    devices/rgb_driver.cpp
    devices/generic_drivers.cpp
    devices/i2c_drivers.cpp
    devices/chain_driver.cpp
    net/network.cpp
    web/web_server.cpp
    web/web_assets_gen.cpp
    system/auth.cpp
    system/power.cpp
    system/usb_storage.cpp
    ${PORTABLE}/src/json.cpp
    ${PORTABLE}/src/chain_codec.cpp
    ${PORTABLE}/src/resource_plan.cpp
    ${PORTABLE}/src/config_model.cpp
    ${PORTABLE}/src/device_catalog.cpp
    ${PORTABLE}/src/custom_proto.cpp
)

idf_component_register(
    SRCS ${SRCS}
    INCLUDE_DIRS "." "board" "core" "devices" "net" "web" "proto" "system" ${PORTABLE}/include
    REQUIRES
        M5IOE1
        M5PM1
        INA226
        io_expander_iap
        pmic_expander_iap
        esp_eth_phy_ip101_compat
        esp_driver_gpio
        esp_driver_uart
        esp_driver_rmt
        esp_driver_i2c
        esp_driver_ledc
        esp_adc
        esp_netif
        esp_eth
        esp_event
        esp_wifi
        esp_http_server
        esp_timer
        esp_iris
        mbedtls
        nvs_flash
        mdns
        app_update
        esp_app_format
        esp_hw_support
        esp_system
        usb
        fatfs
        espressif__usb_host_msc
    PRIV_REQUIRES
        esp_psram
        lwip
)

target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++23 -fexceptions -frtti)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_23)
