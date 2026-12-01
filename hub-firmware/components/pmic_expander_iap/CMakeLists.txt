idf_component_register(SRCS "src/pmic_expander_iap.cpp"
                       INCLUDE_DIRS "src"
                       REQUIRES i2c_bus
                       PRIV_REQUIRES esp_timer freertos)
