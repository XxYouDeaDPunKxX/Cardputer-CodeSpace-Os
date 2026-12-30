#pragma once
#include "fake_idf.hpp"
std::size_t heap_caps_get_free_size(unsigned);
std::size_t heap_caps_get_minimum_free_size(unsigned);
std::size_t heap_caps_get_largest_free_block(unsigned);
