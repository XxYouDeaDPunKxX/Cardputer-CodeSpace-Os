#pragma once
#include <mutex>
using TaskHandle_t=void*;
using portMUX_TYPE=std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
#define portENTER_CRITICAL(p) (p)->lock()
#define portEXIT_CRITICAL(p) (p)->unlock()
#define pdMS_TO_TICKS(n) (n)
inline constexpr int pdPASS=1;
inline constexpr int pdTRUE=1;
inline constexpr unsigned portMAX_DELAY=~0u;
