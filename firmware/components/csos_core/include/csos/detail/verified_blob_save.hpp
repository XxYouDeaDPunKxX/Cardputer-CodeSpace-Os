#pragma once
#include "csos/blob_port.hpp"

namespace csos::detail {
// Schemas and workspace lifetimes stay with each store. This is the shared
// corrupt-only replacement policy and checked write/commit/readback transaction.
template<class Record, class Read, class Validate>
BlobResult saveVerifiedBlob(BlobPort& port, const Record& desired, Record& previous,
                            SettingsSavePolicy policy, Read read, Validate validate) {
    const auto existing = read(port, previous);
    const bool replace = policy == SettingsSavePolicy::ReplaceDamaged;
    if (existing == BlobResult::Ok) {
        const auto format = validate(previous);
        if (format == BlobResult::Ok) {
            if (previous == desired) return BlobResult::Ok;
            if (replace) return BlobResult::InvalidInput;
        } else if (format != BlobResult::Corrupt || !replace) {
            return format;
        }
    } else if (existing == BlobResult::Missing) {
        if (replace) return BlobResult::InvalidInput;
    } else if (existing != BlobResult::Corrupt || !replace) {
        return existing;
    }

    const auto written = port.write(desired.data(), desired.size());
    if (written != BlobResult::Ok) return written;
    const auto committed = port.commit();
    if (committed != BlobResult::Ok) return committed;
    return read(port, previous) == BlobResult::Ok && previous == desired
        ? BlobResult::Ok : BlobResult::VerifyFailed;
}
} // namespace csos::detail
