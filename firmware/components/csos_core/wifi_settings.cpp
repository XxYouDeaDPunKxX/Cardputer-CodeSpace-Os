#include "csos/wifi_settings.hpp"
#include "csos/detail/verified_blob_save.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <new>

namespace csos {
namespace {
using Result = BlobResult;
constexpr unsigned Header = 8, Slot = 98;
using Record = std::array<std::uint8_t, Header + WifiProfiles::Capacity * Slot>;
struct SaveScratch { Record desired,previous; };

bool zeroTail(const std::uint8_t* bytes, unsigned size) {
    const auto end = bytes + size;
    const auto terminator = std::find(bytes, end, 0);
    return terminator != end && std::all_of(terminator, end, [](auto b) { return b == 0; });
}
Result validate(const Record& bytes) {
    if (bytes[0] != 'C' || bytes[1] != 'S' || bytes[2] != 'W' || bytes[3] != '2') return Result::Corrupt;
    if (bytes[4] != 1) return Result::Incompatible;
    const unsigned count = bytes[5], preferred = bytes[6];
    if (count > WifiProfiles::Capacity || (count ? preferred >= count : preferred != 0) || bytes[7]) return Result::Corrupt;
    for (unsigned i = 0; i < WifiProfiles::Capacity; ++i) {
        const auto slot = bytes.data() + Header + i * Slot;
        if (i >= count) {
            if (!std::all_of(slot, slot + Slot, [](auto b) { return b == 0; })) return Result::Corrupt;
        } else {
            if (!slot[0] || !zeroTail(slot, 33) || !zeroTail(slot + 33, 65)) return Result::Corrupt;
            for (unsigned j = 0; j < i; ++j)
                if (std::strcmp(reinterpret_cast<const char*>(slot),
                                reinterpret_cast<const char*>(bytes.data() + Header + j * Slot)) == 0) return Result::Corrupt;
        }
    }
    return Result::Ok;
}
Record encode(const WifiProfiles& profiles) {
    Record bytes{'C','S','W','2',1,profiles.count,profiles.preferred,0};
    for (unsigned i = 0; i < profiles.count; ++i) {
        const auto& profile = profiles.items[i];
        auto slot = bytes.data() + Header + i * Slot;
        std::memcpy(slot, profile.ssid, std::strlen(profile.ssid));
        std::memcpy(slot + 33, profile.password, std::strlen(profile.password));
    }
    return bytes;
}
Result readRecord(BlobPort& port, Record& bytes) {
    std::size_t size = 0;
    const auto result = port.read(bytes.data(), bytes.size(), size);
    if (result != Result::Ok) return result;
    return size == bytes.size() ? Result::Ok : Result::Corrupt;
}
} // namespace

bool wifiProfileValid(const WifiProfile& value) {
    return value.ssid[0] && std::memchr(value.ssid, '\0', sizeof value.ssid)
        && std::memchr(value.password, '\0', sizeof value.password);
}

bool WifiProfiles::valid() const {
    if (count > Capacity || (count ? preferred >= count : preferred != 0)) return false;
    for (unsigned i = 0; i < count; ++i) {
        if (!wifiProfileValid(items[i])) return false;
        for (unsigned j = 0; j < i; ++j)
            if (std::strcmp(items[i].ssid, items[j].ssid) == 0) return false;
    }
    return true;
}
int WifiProfiles::find(const char* name) const {
    if (!name || !valid()) return -1;
    for (unsigned i = 0; i < count; ++i)
        if (std::strncmp(items[i].ssid, name, sizeof items[i].ssid) == 0) return static_cast<int>(i);
    return -1;
}
bool WifiProfiles::remember(const WifiProfile& profile) {
    if (!valid() || !wifiProfileValid(profile)) return false;
    int index = find(profile.ssid);
    if (index < 0) {
        if (count == Capacity) return false;
        index = count++;
    }
    items[index] = profile;
    preferred = static_cast<std::uint8_t>(index);
    return true;
}
bool WifiProfiles::forget(unsigned index) {
    if (!valid() || index >= count) return false;
    for (unsigned i = index; i + 1 < count; ++i) items[i] = items[i + 1];
    items[--count] = {};
    if (count == 0 || preferred == index) preferred = 0;
    else if (preferred > index) --preferred;
    return true;
}
BlobResult WifiSettingsStore::load(WifiProfiles& out) {
    out = {};
    Record bytes{};
    const auto result = readRecord(port_, bytes);
    if (result != Result::Ok) return result;
    const auto format = validate(bytes);
    if (format != Result::Ok) return format;
    out.count = bytes[5]; out.preferred = bytes[6];
    for (unsigned i = 0; i < out.count; ++i) {
        const auto slot = bytes.data() + Header + i * Slot;
        std::memcpy(out.items[i].ssid, slot, 33);
        std::memcpy(out.items[i].password, slot + 33, 65);
    }
    return Result::Ok;
}
BlobResult WifiSettingsStore::save(const WifiProfiles& profiles,SettingsSavePolicy policy) {
    if (!profiles.valid()) return Result::InvalidInput;
    const auto scratch=std::unique_ptr<SaveScratch>(new(std::nothrow) SaveScratch{encode(profiles),{}});
    if(!scratch)return Result::NoMemory;
    const auto& desired=scratch->desired;auto& previous=scratch->previous;
    return detail::saveVerifiedBlob(port_, desired, previous, policy, readRecord, validate);
}
} // namespace csos
