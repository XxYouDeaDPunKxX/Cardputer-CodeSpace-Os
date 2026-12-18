set(csos_ble_sources "ble_controller.cpp")
if(CONFIG_CSOS_BLE_TRIAL)
    list(APPEND csos_ble_sources "ble_trial.cpp" "ble_trial_device.cpp")
endif()
idf_component_register(SRCS ${csos_ble_sources} INCLUDE_DIRS "include"
                       REQUIRES csos_core PRIV_REQUIRES bt csos_device esp_timer freertos)
target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_17)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2)
