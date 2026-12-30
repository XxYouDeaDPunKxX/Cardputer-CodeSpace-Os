#pragma once
#include "csos/blob_port.hpp"
#include "csos/storage_diagnostic.hpp"
#include "nvs.h"

namespace csos {
// Private adapter. One application-task owner; names/keys have static lifetime.
class NvsBlobPort final : public BlobPort {
public:
    NvsBlobPort(const char* name, const char* key) : name_(name), key_(key) {}
    ~NvsBlobPort() override;
    NvsBlobPort(const NvsBlobPort&) = delete;
    NvsBlobPort& operator=(const NvsBlobPort&) = delete;
    BlobResult read(std::uint8_t*, std::size_t, std::size_t&) override;
    BlobResult write(const std::uint8_t*, std::size_t) override;
    BlobResult commit() override;
private:
    BlobResult initialize();
    void closePending();
    void report(DiagnosticFault,const char* operation,esp_err_t error);
    const char* name_;
    const char* key_;
    bool initialized_ = false, pending_ = false;
    nvs_handle_t writeHandle_{};
};
} // namespace csos
