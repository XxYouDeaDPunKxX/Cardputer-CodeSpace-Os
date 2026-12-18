#pragma once
#include <cstddef>
inline constexpr unsigned MALLOC_CAP_INTERNAL=1, MALLOC_CAP_8BIT=2, MALLOC_CAP_DMA=4;
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
