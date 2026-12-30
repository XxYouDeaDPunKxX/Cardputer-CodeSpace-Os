#pragma once
#include <cstddef>
#include <cstdint>
using BaseType_t=int; using UBaseType_t=unsigned; using TickType_t=std::uint32_t;
using TaskHandle_t=void*;
constexpr int pdTRUE=1;
TaskHandle_t xTaskGetCurrentTaskHandle();
struct Queue; using QueueHandle_t=Queue*;
QueueHandle_t xQueueCreate(UBaseType_t,UBaseType_t);
void vQueueDelete(QueueHandle_t);
BaseType_t xQueueSend(QueueHandle_t,const void*,TickType_t);
BaseType_t xQueueReceive(QueueHandle_t,void*,TickType_t);
constexpr unsigned MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2;
void* heap_caps_malloc(std::size_t,unsigned);
void heap_caps_free(void*);
struct portMUX_TYPE { unsigned unused=0; };
#define portMUX_INITIALIZER_UNLOCKED {}
void fakeEnter(); void fakeExit();
#define portENTER_CRITICAL(mux) fakeEnter()
#define portEXIT_CRITICAL(mux) fakeExit()
