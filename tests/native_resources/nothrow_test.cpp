#include <cstdio>
#include <cstdlib>
#include <new>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (false)

static bool refuse;
static unsigned handlerCalls;
extern "C" void* __real_malloc(std::size_t);
extern "C" void* __wrap_malloc(std::size_t size) {
    return refuse ? nullptr : __real_malloc(size);
}

// Reproduce IDF's exception-disabled throwing-new failure, not the host's catch.
void* operator new(std::size_t size) {
    if (void* value = std::malloc(size ? size : 1)) return value;
    std::fputs("IDF allocation abort reached\n", stderr);
    std::abort();
}
void* operator new[](std::size_t size) { return ::operator new(size); }

int main() {
    auto* scalar = ::operator new(16, std::nothrow);
    auto* array = ::operator new[](24577, std::nothrow);
    CHECK(scalar && array);
    ::operator delete(scalar);
    ::operator delete[](array);
    refuse = true;
    CHECK(::operator new(16, std::nothrow) == nullptr);
    CHECK(::operator new[](24577, std::nothrow) == nullptr);
    std::set_new_handler([] { ++handlerCalls; refuse = false; });
    scalar = ::operator new(16, std::nothrow);
    CHECK(scalar && handlerCalls == 1);
    ::operator delete(scalar);
    std::set_new_handler(nullptr);
    scalar = ::operator new(0, std::nothrow);
    array = ::operator new[](0, std::nothrow);
    CHECK(scalar && array);
    ::operator delete(scalar);
    ::operator delete[](array);
    std::puts("PASS IDF nothrow scalar/array refusal, handler retry and zero size");
}
