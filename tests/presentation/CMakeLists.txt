cmake_minimum_required(VERSION 3.16)
project(csos_presentation_checks LANGUAGES C CXX)
set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(CSOS_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(SDL_ROOT "" CACHE PATH "SDL2 development prefix containing include/ and lib/")
if(NOT SDL_ROOT)
    message(FATAL_ERROR "Pass -DSDL_ROOT=<SDL2 development prefix>")
endif()
find_library(SDL_LIBRARY NAMES SDL2 PATHS "${SDL_ROOT}/lib" NO_DEFAULT_PATH REQUIRED)
set(M5_SOURCE "${CSOS_ROOT}/firmware/components/M5GFX/src")
# Match the pinned library's native source groups, selecting its SDL platform.
file(GLOB M5_SOURCES
    "${M5_SOURCE}/*.cpp" "${M5_SOURCE}/lgfx/v1/*.cpp"
    "${M5_SOURCE}/lgfx/v1/misc/*.cpp" "${M5_SOURCE}/lgfx/v1/panel/*.cpp"
    "${M5_SOURCE}/lgfx/v1/touch/*.cpp" "${M5_SOURCE}/lgfx/v1/platforms/sdl/*.cpp"
    "${M5_SOURCE}/lgfx/utility/*.c" "${M5_SOURCE}/lgfx/Fonts/efont/*.c"
    "${M5_SOURCE}/lgfx/Fonts/IPA/*.c")
add_library(m5_host STATIC ${M5_SOURCES})
target_include_directories(m5_host SYSTEM PUBLIC "${M5_SOURCE}" "${SDL_ROOT}/include")
target_compile_options(m5_host PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(m5_host PUBLIC "${SDL_LIBRARY}")
add_library(jpegdec_host STATIC "${CSOS_ROOT}/firmware/components/JPEGDEC/vendor/JPEGDEC.cpp")
target_include_directories(jpegdec_host SYSTEM PUBLIC "${CSOS_ROOT}/firmware/components/JPEGDEC/vendor")
target_compile_definitions(jpegdec_host PUBLIC NO_SIMD=1 CSOS_JPEGDEC_CODEC=1)
target_compile_options(jpegdec_host PRIVATE -O2)
file(GLOB CORE_SOURCES "${CSOS_ROOT}/firmware/components/csos_core/*.cpp")
add_library(csos_render_check STATIC ${CORE_SOURCES}
    "${CSOS_ROOT}/firmware/components/csos_ui/local_renderer.cpp"
    "${CSOS_ROOT}/firmware/components/csos_ui/local_presenter.cpp"
    "${CSOS_ROOT}/firmware/components/csos_ui/desktop_image.cpp"
    "${CSOS_ROOT}/firmware/components/csos_ui/desktop_frame.cpp")
target_include_directories(csos_render_check PUBLIC
    "${CSOS_ROOT}/firmware/components/csos_core/include"
    "${CSOS_ROOT}/firmware/components/csos_ui/include")
target_link_libraries(csos_render_check PUBLIC m5_host jpegdec_host)
target_compile_options(csos_render_check PRIVATE -Wall -Wextra -Werror -ffunction-sections -fdata-sections)
add_executable(home_render home_render.cpp)
target_link_libraries(home_render PRIVATE csos_render_check)
target_compile_options(home_render PRIVATE -Wall -Wextra -Werror)
target_link_options(home_render PRIVATE -Wl,--gc-sections)
add_executable(text_clip_check text_clip_test.cpp)
target_link_libraries(text_clip_check PRIVATE csos_render_check)
target_compile_options(text_clip_check PRIVATE -Wall -Wextra -Werror -ffunction-sections -fdata-sections)
target_link_options(text_clip_check PRIVATE -Wl,--gc-sections)
add_executable(local_presenter_check local_presenter_test.cpp)
target_link_libraries(local_presenter_check PRIVATE csos_render_check)
target_compile_options(local_presenter_check PRIVATE -Wall -Wextra -Werror)
target_link_options(local_presenter_check PRIVATE -Wl,--gc-sections)
add_executable(partial_presenter_check partial_presenter_test.cpp)
target_link_libraries(partial_presenter_check PRIVATE csos_render_check)
target_compile_options(partial_presenter_check PRIVATE -Wall -Wextra -Werror)
add_executable(application_boot_check application_boot_test.cpp "${CSOS_ROOT}/firmware/main/application.cpp")
target_include_directories(application_boot_check PRIVATE application_idf "${CSOS_ROOT}/firmware/components/csos_device/include")
target_link_libraries(application_boot_check PRIVATE csos_render_check)
target_compile_options(application_boot_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_boot_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_check application_desktop_test.cpp "${CSOS_ROOT}/firmware/main/application.cpp")
target_include_directories(application_desktop_check PRIVATE application_idf "${CSOS_ROOT}/firmware/components/csos_device/include")
target_link_libraries(application_desktop_check PRIVATE csos_render_check)
target_compile_options(application_desktop_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_fps_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/fps_probe_device.cpp")
target_include_directories(application_desktop_fps_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_fps/idf" "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_fps_check PRIVATE CONFIG_CSOS_FPS_PROBE=1)
target_link_libraries(application_desktop_fps_check PRIVATE csos_render_check)
target_compile_options(application_desktop_fps_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_fps_check PRIVATE -Wl,--gc-sections)
add_library(trace_sdk_crc STATIC "${CSOS_ROOT}/.tools/idf544/components/esp_rom/patches/esp_rom_crc.c")
target_include_directories(trace_sdk_crc PRIVATE "${CSOS_ROOT}/tests/native_trace/idf")
add_executable(application_desktop_trace_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/frame_trace_device.cpp")
target_include_directories(application_desktop_trace_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_fps/idf" "${CSOS_ROOT}/.tools/idf544/components/esp_rom/include"
    "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_trace_check PRIVATE CONFIG_CSOS_FRAME_TRACE=1)
target_link_libraries(application_desktop_trace_check PRIVATE csos_render_check trace_sdk_crc)
target_compile_options(application_desktop_trace_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_trace_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_ui_trace_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/ui_stall_trace_device.cpp")
target_include_directories(application_desktop_ui_trace_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_fps/idf" "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_ui_trace_check PRIVATE CONFIG_CSOS_UI_TRACE=1)
target_link_libraries(application_desktop_ui_trace_check PRIVATE csos_render_check)
target_compile_options(application_desktop_ui_trace_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_ui_trace_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_media_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_ui/desktop_image.cpp"
    "${CSOS_ROOT}/firmware/components/csos_ui/desktop_frame.cpp")
target_include_directories(application_desktop_media_check PRIVATE application_idf
    "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_media_check PRIVATE CONFIG_CSOS_MEDIA_TELEMETRY=1)
target_link_libraries(application_desktop_media_check PRIVATE csos_render_check)
target_compile_options(application_desktop_media_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_media_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_input_telemetry_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/input_telemetry_device.cpp")
target_include_directories(application_desktop_input_telemetry_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_fps/idf" "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_input_telemetry_check PRIVATE CONFIG_CSOS_INPUT_TELEMETRY=1)
target_link_libraries(application_desktop_input_telemetry_check PRIVATE csos_render_check)
target_compile_options(application_desktop_input_telemetry_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_input_telemetry_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_microphone_trace_check application_desktop_test.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp")
target_include_directories(application_desktop_microphone_trace_check PRIVATE application_idf
    "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_microphone_trace_check PRIVATE CONFIG_CSOS_MICROPHONE_TRACE=1)
target_link_libraries(application_desktop_microphone_trace_check PRIVATE csos_render_check)
target_compile_options(application_desktop_microphone_trace_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_microphone_trace_check PRIVATE -Wl,--gc-sections)
add_executable(application_desktop_usb_health_check application_desktop_test.cpp usb_health_ports.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/diagnostic_usb_console.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/usb_health_device.cpp")
target_include_directories(application_desktop_usb_health_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_usb_health/idf" "${CSOS_ROOT}/tests/native_microphone_trace/idf"
    "${CSOS_ROOT}/tests/native_transport" "${CSOS_ROOT}/firmware/components/csos_device/include")
target_compile_definitions(application_desktop_usb_health_check PRIVATE CONFIG_CSOS_USB_HEALTH=1)
target_link_libraries(application_desktop_usb_health_check PRIVATE csos_render_check)
target_compile_options(application_desktop_usb_health_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_usb_health_check PRIVATE -Wl,--gc-sections)

add_executable(application_desktop_ble_trial_check application_desktop_test.cpp usb_health_ports.cpp
    "${CSOS_ROOT}/firmware/main/application.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/diagnostic_usb_console.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/usb_health_device.cpp")
target_include_directories(application_desktop_ble_trial_check PRIVATE application_idf
    "${CSOS_ROOT}/tests/native_usb_health/idf" "${CSOS_ROOT}/tests/native_microphone_trace/idf"
    "${CSOS_ROOT}/tests/native_transport" "${CSOS_ROOT}/firmware/components/csos_device/include"
    "${CSOS_ROOT}/firmware/components/csos_ble/include")
target_compile_definitions(application_desktop_ble_trial_check PRIVATE CONFIG_CSOS_USB_HEALTH=1 CONFIG_CSOS_BLE_TRIAL=1)
target_link_libraries(application_desktop_ble_trial_check PRIVATE csos_render_check)
target_compile_options(application_desktop_ble_trial_check PRIVATE -Wall -Wextra -Werror)
target_link_options(application_desktop_ble_trial_check PRIVATE -Wl,--gc-sections)

# The native pilot observes the same completed presentation metadata as the
# real-board USB runner. Its port does not inject inputs or call UI handlers.
foreach(application_target IN ITEMS application_desktop_check application_desktop_fps_check
        application_desktop_trace_check application_desktop_ui_trace_check
        application_desktop_media_check application_desktop_input_telemetry_check
        application_desktop_microphone_trace_check application_desktop_usb_health_check application_desktop_ble_trial_check)
    target_compile_definitions(${application_target} PRIVATE CONFIG_CSOS_UI_AUTOMATION=1)
endforeach()

# Exercise the real session presentation owner inside existing application
# fixtures; their adapter schedules one owner step per copied snapshot.
get_property(CSOS_CHECK_TARGETS DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(target IN LISTS CSOS_CHECK_TARGETS)
    if(target MATCHES "^application_desktop")
        target_include_directories(${target} PRIVATE "${CSOS_ROOT}/firmware/components/csos_device")
        target_sources(${target} PRIVATE "${CSOS_ROOT}/firmware/components/csos_device/desktop_presentation_owner.cpp")
    endif()
endforeach()

add_executable(presentation_owner_check ../native_presentation/owner_test.cpp
    "${CSOS_ROOT}/firmware/components/csos_device/desktop_presentation_owner.cpp"
    "${CSOS_ROOT}/firmware/components/csos_device/desktop_presentation.cpp")
target_include_directories(presentation_owner_check PRIVATE ../native_presentation/idf application_idf
    "${CSOS_ROOT}/firmware/components/csos_device/include")
target_link_libraries(presentation_owner_check PRIVATE csos_render_check)
target_compile_options(presentation_owner_check PRIVATE -Wall -Wextra -Werror)
