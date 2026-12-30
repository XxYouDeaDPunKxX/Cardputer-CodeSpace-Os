#pragma once
#include <cstddef>
#include <cstdint>

namespace csos {
enum class BlobResult : std::uint8_t {
    Ok, Missing, Corrupt, Incompatible, InvalidInput, Io, WriteFailed, CommitFailed, VerifyFailed, NoMemory,
};
// ReplaceDamaged requires a separate visible confirmation for this archive and
// candidate. It permits Corrupt only, or verifying that exact prior candidate.
enum class SettingsSavePolicy : std::uint8_t { PreserveInvalid, ReplaceDamaged };
class BlobPort {
public:
    virtual ~BlobPort() = default;
    virtual BlobResult read(std::uint8_t* out, std::size_t capacity, std::size_t& size) = 0;
    virtual BlobResult write(const std::uint8_t* bytes, std::size_t size) = 0;
    virtual BlobResult commit() = 0;
};
} // namespace csos
