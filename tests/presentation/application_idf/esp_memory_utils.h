#pragma once
namespace fakeMemory { inline bool dmaCapable=true; }
inline bool esp_ptr_dma_capable(const void* pointer) {
    return pointer && fakeMemory::dmaCapable;
}
