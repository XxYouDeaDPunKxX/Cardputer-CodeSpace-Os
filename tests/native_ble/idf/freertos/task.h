#pragma once
#include "FreeRTOS.h"
int xTaskCreate(void (*)(void*),const char*,unsigned,void*,unsigned,TaskHandle_t*);
int xTaskCreatePinnedToCore(void (*)(void*),const char*,unsigned,void*,unsigned,TaskHandle_t*,int);
void vTaskDelay(unsigned);
unsigned uxTaskGetStackHighWaterMark(TaskHandle_t);
void xTaskNotifyGive(TaskHandle_t);
unsigned ulTaskNotifyTake(int,unsigned);
