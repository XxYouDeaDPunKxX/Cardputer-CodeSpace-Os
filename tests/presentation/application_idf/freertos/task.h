#include "FreeRTOS.h"
void vTaskDelay(TickType_t);
unsigned uxTaskGetStackHighWaterMark(void*);

inline void vTaskPrioritySet(void*,unsigned) {}
