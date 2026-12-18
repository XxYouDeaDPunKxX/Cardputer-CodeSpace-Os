#include "csos/calibration_store.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>

namespace csos {

namespace {
using Result = CalibrationStoreResult;
using Record = std::array<std::uint8_t, 64>;
static_assert(sizeof(double) == 8 && std::numeric_limits<double>::is_iec559,
              "Calibration records require IEEE754 binary64 doubles");

bool validGeometry(CalibrationGeometry g) { return g.width != 0 && g.height != 0 && g.orientation < 4; }
bool validMap(const AffineCalibration& map) {
    CalibrationPoint projected;
    return projectCalibration(map, {2048,2048}, projected);
}

void encodeDouble(Record& bytes, unsigned offset, double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    for (unsigned i = 0; i < 8; ++i) bytes[offset + i] = static_cast<std::uint8_t>(bits >> (8 * i));
}
double decodeDouble(const Record& bytes, unsigned offset) {
    std::uint64_t bits = 0;
    for (unsigned i = 0; i < 8; ++i) bits |= std::uint64_t{bytes[offset + i]} << (8 * i);
    double value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}
Record encode(CalibrationGeometry g, const AffineCalibration& map) {
    Record bytes{'C','S','C','2',1,0};
    bytes[6] = g.width & 0xFF; bytes[7] = g.width >> 8;
    bytes[8] = g.height & 0xFF; bytes[9] = g.height >> 8;
    bytes[10] = g.orientation;
    bytes[11] = 1; // Explicit binary64, little-endian coefficient format.
    const double coefficients[]{map.a, map.b, map.c, map.d, map.e, map.f};
    for (unsigned i = 0; i < 6; ++i) encodeDouble(bytes, 16 + 8 * i, coefficients[i]);
    return bytes;
}
Result decode(const Record& bytes, CalibrationGeometry expected, AffineCalibration& out) {
    if (bytes[0] != 'C' || bytes[1] != 'S' || bytes[2] != 'C' || bytes[3] != '2') return Result::Corrupt;
    if (bytes[4] != 1 || bytes[5] != 0 || bytes[11] != 1) return Result::Incompatible;
    for (unsigned i = 12; i < 16; ++i) if (bytes[i] != 0) return Result::Corrupt;
    const CalibrationGeometry actual{static_cast<std::uint16_t>(bytes[6] | (bytes[7] << 8)),
                                      static_cast<std::uint16_t>(bytes[8] | (bytes[9] << 8)), bytes[10]};
    if (!validGeometry(actual)) return Result::Corrupt;
    if (actual.width != expected.width || actual.height != expected.height ||
        actual.orientation != expected.orientation) return Result::Incompatible;
    const AffineCalibration candidate{decodeDouble(bytes,16), decodeDouble(bytes,24), decodeDouble(bytes,32),
                                       decodeDouble(bytes,40), decodeDouble(bytes,48), decodeDouble(bytes,56)};
    if (!validMap(candidate)) return Result::Corrupt;
    out = candidate;
    return Result::Ok;
}
Result readRecord(CalibrationBlobPort& port, Record& record) {
    std::size_t size = 0;
    const auto result = port.read(record.data(), record.size(), size);
    if (result != Result::Ok) return result;
    return size == record.size() ? Result::Ok : Result::Corrupt;
}
}

CalibrationStoreResult CalibrationStore::load(CalibrationGeometry geometry, AffineCalibration& out) {
    out = {};
    if (!validGeometry(geometry)) return Result::InvalidInput;
    Record bytes{};
    const auto result = readRecord(port_, bytes);
    return result == Result::Ok ? decode(bytes, geometry, out) : result;
}

CalibrationStoreResult CalibrationStore::saveAccepted(CalibrationGeometry geometry, const AffineCalibration& map,CalibrationSavePolicy policy) {
    if (!validGeometry(geometry) || !validMap(map)) return Result::InvalidInput;
    const auto desired = encode(geometry, map);
    Record previous{};
    const auto priorRead = readRecord(port_, previous);
    const bool replace=policy==CalibrationSavePolicy::ReplaceDamaged;
    if (priorRead == Result::Ok) {
        AffineCalibration prior;
        const auto priorFormat = decode(previous, geometry, prior);
        if(priorFormat==Result::Ok) {
            if(previous==desired)return Result::Ok;
            if(replace)return Result::InvalidInput;
        }else if(priorFormat!=Result::Corrupt || !replace)return priorFormat;
    } else if(priorRead==Result::Missing) {
        if(replace)return Result::InvalidInput;
    } else if(priorRead!=Result::Corrupt || !replace)return priorRead;
    const auto written = port_.write(desired.data(), desired.size());
    if (written != Result::Ok) return written;
    const auto committed = port_.commit();
    if (committed != Result::Ok) return committed;
    Record verified{};
    if (readRecord(port_, verified) != Result::Ok || verified != desired) return Result::VerifyFailed;
    return Result::Ok;
}

} // namespace csos
