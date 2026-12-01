idf_component_register(
    SRC_DIRS "src" "interface"
    INCLUDE_DIRS "src" "interface"
    REQUIRES esp_driver_i2c
)

target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_23)
target_compile_features(${COMPONENT_LIB} PUBLIC c_std_23)
target_compile_options(${COMPONENT_LIB} PRIVATE -fexceptions -frtti)
