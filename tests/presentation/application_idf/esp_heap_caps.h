#pragma once
#include <cstddef>
constexpr unsigned MALLOC_CAP_INTERNAL=1,MALLOC_CAP_8BIT=2,MALLOC_CAP_DMA=4;
void* heap_caps_malloc(std::size_t,unsigned);
void* heap_caps_aligned_alloc(std::size_t,std::size_t,unsigned);
void heap_caps_free(void*);
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
