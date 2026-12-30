#pragma once
#include <cstdint>
#include <mutex>
using TickType_t=std::uint32_t;
using TaskHandle_t=void*;
using BaseType_t=int;
using portMUX_TYPE=std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(m) (m)->lock()
#define portEXIT_CRITICAL(m) (m)->unlock()
#define pdMS_TO_TICKS(ms) (ms)
constexpr int pdPASS=1;
