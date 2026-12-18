cmake_minimum_required(VERSION 3.16)
get_filename_component(CSOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
if(NOT EXISTS "${CSOS_ROOT}/firmware/managed_components/espressif__esp_websocket_client/CMakeLists.txt")
    message(FATAL_ERROR "Resolve the normal firmware's pinned managed components first; see docs/building.md")
endif()
set(EXTRA_COMPONENT_DIRS "${CSOS_ROOT}/firmware/components" "${CSOS_ROOT}/firmware/managed_components" "${CSOS_ROOT}/firmware/main")
set(SDKCONFIG "${CMAKE_BINARY_DIR}/sdkconfig" CACHE FILEPATH "Isolated resource-probe configuration")
set(SDKCONFIG_DEFAULTS "${CSOS_ROOT}/firmware/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main bt csos_ble)
project(cardputer_codespace_os)
idf_component_get_property(csos_json_library json COMPONENT_LIB)
target_compile_definitions(${csos_json_library} PRIVATE CJSON_NESTING_LIMIT=32)
# Match the product's application/display optimization policy before comparing
# controller link costs. Keep the SDK debug/task-wrapper policy unchanged.
foreach(csos_performance_component IN ITEMS M5GFX M5Unified csos_core csos_device csos_ui main)
    idf_component_get_property(csos_performance_library ${csos_performance_component} COMPONENT_LIB)
    target_compile_options(${csos_performance_library} PRIVATE -O2)
endforeach()
idf_build_get_property(probe_elf EXECUTABLE)
idf_component_get_property(csos_ble_library csos_ble COMPONENT_LIB)
target_sources(${csos_ble_library} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/lifetime_link.cpp")
# Keep the actual dependency; a plain -u may leave an undefined symbol behind.
target_link_options(${probe_elf} PRIVATE
    "-Wl,--require-defined=csos_ble_lifetime_link"
    "-Wl,--require-defined=esp_bt_controller_init"
    "-Wl,--require-defined=esp_bt_controller_enable"
    "-Wl,--require-defined=esp_bt_controller_disable"
    "-Wl,--require-defined=esp_bt_controller_deinit"
    "-Wl,--require-defined=esp_vhci_host_check_send_available"
    "-Wl,--require-defined=esp_vhci_host_send_packet"
    "-Wl,--require-defined=esp_vhci_host_register_callback")
