idf_component_register(SRCS "main.c" PRIV_REQUIRES esp_driver_gpio esp_driver_spi esp_hw_support)
target_compile_definitions(${COMPONENT_LIB} PRIVATE VITALHOP_ROLE=${VITALHOP_ROLE})
