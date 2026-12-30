idf_component_register(SRCS "main.cpp" "device_qualification.cpp" "application.cpp"
                       REQUIRES csos_core csos_device csos_ui log freertos esp_timer)

# A single application frame must not consume over a quarter of its4KiB task.
# This catches optimized inlining regressions; runtime call-chain checks remain.
set_source_files_properties(application.cpp PROPERTIES COMPILE_OPTIONS "-Werror=frame-larger-than=1024")
