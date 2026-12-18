#pragma once
#include "fake_idf.hpp"
void vTaskDelete(TaskHandle_t);
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t);
