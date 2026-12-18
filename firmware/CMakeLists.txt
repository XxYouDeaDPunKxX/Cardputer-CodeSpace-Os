cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
set(COMPONENTS main)
option(CSOS_BLE_TRIAL_BUILD "Root the diagnostic-only BLE controller dependency" OFF)
if(CSOS_BLE_TRIAL_BUILD)
    list(APPEND COMPONENTS bt csos_ble)
endif()
project(cardputer_codespace_os)
if(CSOS_BLE_TRIAL_BUILD AND NOT CONFIG_CSOS_BLE_TRIAL)
    message(FATAL_ERROR "BLE trial root requires sdkconfig.daily-use and sdkconfig.ble-trial")
endif()

# Bound recursion in the SDK parser used by the control worker. This is an
# application stack bound, also used by host replay, not a vendor source edit.
idf_component_get_property(csos_json_library json COMPONENT_LIB)
target_compile_definitions(${csos_json_library} PRIVATE CJSON_NESTING_LIMIT=32)

# Optimize application/display work without dropping the SDK debug policy's
# FreeRTOS task wrapper. Use public component targets; leave vendor sources and
# safety settings intact. Verify effective flags in compile_commands.json.
foreach(csos_performance_component IN ITEMS M5GFX M5Unified csos_core csos_device csos_ui main)
    idf_component_get_property(csos_performance_library ${csos_performance_component} COMPONENT_LIB)
    target_compile_options(${csos_performance_library} PRIVATE -O2)
endforeach()
