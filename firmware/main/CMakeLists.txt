idf_component_register(SRCS "main.cpp" "device_qualification.cpp" "application.cpp"
                       REQUIRES csos_core csos_device csos_ui log freertos esp_timer)
# The root is explicit in the diagnostic build; ordinary builds do not acquire
# BT. SDK requirements expand before Kconfig, so do not gate REQUIRES on CONFIG.
idf_component_optional_requires(PRIVATE csos_ble)

# A single application frame must not consume over a quarter of its4KiB task.
# This catches optimized inlining regressions; runtime call-chain checks remain.
set_source_files_properties(application.cpp PROPERTIES COMPILE_OPTIONS "-Werror=frame-larger-than=1024")
