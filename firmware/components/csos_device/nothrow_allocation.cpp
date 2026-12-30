#include "sdkconfig.h"
#include <cstdlib>
#include <new>

#if !CONFIG_COMPILER_CXX_EXCEPTIONS
namespace {
// IDF's exception stubs abort before libstdc++'s nothrow catch can run.
// Espressif: esp-idf#18226. Keep recoverable allocation failures recoverable.
void* allocateNothrow(std::size_t size) noexcept {
    for (;;) {
        if (void* value = std::malloc(size ? size : 1)) return value;
        const auto handler = std::get_new_handler();
        if (!handler) return nullptr;
        handler();
    }
}
} // namespace

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return allocateNothrow(size);
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return allocateNothrow(size);
}
#endif
