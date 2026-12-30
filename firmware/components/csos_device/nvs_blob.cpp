#include "nvs_blob.hpp"
#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_timer.h"

namespace csos {
namespace {
StorageDiagnostic latest;
using Result = BlobResult;
Result readError(esp_err_t error) {
    if (error == ESP_OK) return Result::Ok;
    if (error == ESP_ERR_NVS_NOT_FOUND) return Result::Missing;
    if (error == ESP_ERR_NVS_NEW_VERSION_FOUND) return Result::Incompatible;
    if (error == ESP_ERR_NVS_TYPE_MISMATCH || error == ESP_ERR_NVS_INVALID_LENGTH ||
        error == ESP_ERR_NVS_CORRUPT_KEY_PART) return Result::Corrupt;
    return Result::Io;
}
struct ReadHandle {
    nvs_handle_t value{};
    bool open = false;
    ~ReadHandle() { if (open) nvs_close(value); }
};
} // namespace

StorageDiagnostic storageDiagnostic(){return latest;}

NvsBlobPort::~NvsBlobPort() { closePending(); }

void NvsBlobPort::report(DiagnosticFault cause,const char* operation,esp_err_t error) {
    if(error==ESP_OK || error==ESP_ERR_NVS_NOT_FOUND)return;
    latest={latest.serial+1,static_cast<std::uint32_t>(esp_timer_get_time()/1000),cause,error,name_};
    ESP_LOGE("settings_store", "%s %s failed: %s", name_, operation, esp_err_to_name(error));
}

BlobResult NvsBlobPort::read(std::uint8_t* out, std::size_t capacity, std::size_t& size) {
    size = 0;
    if (!out || capacity == 0 || pending_) return Result::Io;
    const auto initialized = initialize();
    if (initialized != Result::Ok) return initialized;
    ReadHandle handle;
    auto error = nvs_open(name_, NVS_READONLY, &handle.value);
    report(DiagnosticFault::StorageOpen,"read open",error);
    if (error != ESP_OK) return readError(error);
    handle.open = true;
    std::size_t required = 0;
    error = nvs_get_blob(handle.value, key_, nullptr, &required);
    report(DiagnosticFault::StorageRead,"blob length",error);
    if (error != ESP_OK) return readError(error);
    if (required == 0 || required > capacity) return Result::Corrupt;
    std::size_t actual = capacity;
    error = nvs_get_blob(handle.value, key_, out, &actual);
    report(DiagnosticFault::StorageRead,"blob read",error);
    if (error != ESP_OK) return readError(error);
    if (actual != required) return Result::Corrupt;
    size = actual;
    return Result::Ok;
}

BlobResult NvsBlobPort::write(const std::uint8_t* bytes, std::size_t size) {
    if (!bytes || size == 0 || pending_) return Result::WriteFailed;
    const auto initialized = initialize();
    if (initialized != Result::Ok) return initialized;
    auto error = nvs_open(name_, NVS_READWRITE, &writeHandle_);
    report(DiagnosticFault::StorageOpen,"write open",error);
    if (error != ESP_OK) return Result::WriteFailed;
    pending_ = true;
    error = nvs_set_blob(writeHandle_, key_, bytes, size);
    report(DiagnosticFault::StorageWrite,"blob write",error);
    if (error != ESP_OK) {
        closePending();
        return Result::WriteFailed;
    }
    return Result::Ok;
}

BlobResult NvsBlobPort::commit() {
    if (!pending_) return Result::CommitFailed;
    const auto error = nvs_commit(writeHandle_);
    report(DiagnosticFault::StorageCommit,"commit",error);
    closePending();
    return error == ESP_OK ? Result::Ok : Result::CommitFailed;
}

BlobResult NvsBlobPort::initialize() {
    if (initialized_) return Result::Ok;
    const auto error = nvs_flash_init();
    report(DiagnosticFault::StorageOpen,"initialization",error);
    if (error != ESP_OK) {
        // A missing partition is not a missing product record. No erase/retry.
        return error == ESP_ERR_NVS_NEW_VERSION_FOUND ? Result::Incompatible : Result::Io;
    }
    initialized_ = true;
    return Result::Ok;
}
void NvsBlobPort::closePending() {
    if (pending_) nvs_close(writeHandle_);
    pending_ = false;
}
} // namespace csos
