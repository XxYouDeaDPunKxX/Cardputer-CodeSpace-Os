#pragma once
#include <cstddef>
#define MALLOC_CAP_INTERNAL 2048
#define MALLOC_CAP_8BIT 4
#define MALLOC_CAP_DMA 8
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
