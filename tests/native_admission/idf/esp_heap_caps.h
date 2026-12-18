#pragma once
#include <cstddef>
#include <cstdint>
#include "esp_err.h"
constexpr unsigned MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2,MALLOC_CAP_DMA=4;
using esp_alloc_failed_hook_t=void(*)(std::size_t,std::uint32_t,const char*);
esp_err_t heap_caps_register_failed_alloc_callback(esp_alloc_failed_hook_t);
esp_err_t heap_caps_monitor_local_minimum_free_size_start();
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
