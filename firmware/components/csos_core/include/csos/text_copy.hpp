#pragma once
#include <cstdio>
#include <cstring>
namespace csos {
// Canonical field bytes matter to exact view comparison, including the tail.
template<std::size_t N> void copyText(char (&out)[N],const char* value) {
    std::memset(out,0,N);
    std::snprintf(out,N,"%.*s",static_cast<int>(N-1),value?value:"");
}
} // namespace csos
