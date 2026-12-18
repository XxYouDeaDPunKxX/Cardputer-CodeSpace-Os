#pragma once
#include <cstdint>
#include <esp_err.h>
enum esp_apptrace_dest_t {ESP_APPTRACE_DEST_JTAG=1,ESP_APPTRACE_DEST_UART=2};
esp_err_t esp_apptrace_write(esp_apptrace_dest_t,const void*,std::uint32_t,std::uint32_t);
