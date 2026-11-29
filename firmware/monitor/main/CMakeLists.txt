set(sources network.c)
if(VITALHOP_ROLE STREQUAL "1")
    list(APPEND sources sensors.c optical.c features.c)
else()
    list(APPEND sources dashboard.c)
endif()
idf_component_register(SRCS ${sources} INCLUDE_DIRS "." EMBED_TXTFILES index.html
    PRIV_REQUIRES esp_driver_spi esp_driver_gpio esp_driver_i2c esp_adc esp_timer esp_hw_support esp_wifi esp_http_server nvs_flash esp_netif esp_event lwip)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VITALHOP_ROLE=${VITALHOP_ROLE})
