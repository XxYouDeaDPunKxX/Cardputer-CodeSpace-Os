#pragma once
#include "csos/diagnostics.hpp"
namespace csos {
struct StorageDiagnostic {
    std::uint64_t serial=0;
    std::uint32_t atMs=0;
    DiagnosticFault cause=DiagnosticFault::None;
    std::int32_t nativeError=0;
    const char* archive=nullptr; // Adapter-owned static namespace, never record bytes.
};
// Same application-task owner as the four NVS ports. Latest actual SDK failure.
StorageDiagnostic storageDiagnostic();
} // namespace csos
