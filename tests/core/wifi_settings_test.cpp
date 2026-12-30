#include "csos/wifi_settings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (false)
using namespace csos;
using Result = BlobResult;

static WifiProfile profile(const char* name, const char* password = "sample-pass") {
    WifiProfile value{};
    std::strncpy(value.ssid, name, sizeof value.ssid - 1);
    std::strncpy(value.password, password, sizeof value.password - 1);
    return value;
}
struct MemoryBlob : BlobPort {
    std::vector<std::uint8_t> bytes, staged;
    Result readResult = Result::Ok, writeResult = Result::Ok, commitResult = Result::Ok;
    unsigned reads = 0, writes = 0, commits = 0;
    bool badReadback = false;
    int flip = -1;
    Result read(std::uint8_t* out, std::size_t capacity, std::size_t& size) override {
        ++reads; size = 0;
        if (readResult != Result::Ok) return readResult;
        if (badReadback && commits) return Result::Io;
        if (bytes.empty()) return Result::Missing;
        size = bytes.size();
        if (size > capacity) return Result::Corrupt;
        std::copy(bytes.begin(), bytes.end(), out);
        return Result::Ok;
    }
    Result write(const std::uint8_t* data, std::size_t size) override {
        ++writes;
        if (writeResult != Result::Ok) return writeResult;
        staged.assign(data, data + size);
        return Result::Ok;
    }
    Result commit() override {
        ++commits;
        if (commitResult != Result::Ok) return commitResult;
        bytes = staged;
        if (flip >= 0) bytes[flip] ^= 1;
        return Result::Ok;
    }
};

static void eight_profiles_replace_without_growing_and_reject_a_ninth() {
    WifiProfiles list;
    CHECK(list.valid() && list.count == 0);
    for (unsigned i = 0; i < 8; ++i) {
        const auto name = std::string("network-") + std::to_string(i);
        CHECK(list.remember(profile(name.c_str())));
        CHECK(list.preferred == i);
    }
    CHECK(list.count == 8 && !list.remember(profile("ninth")));
    CHECK(list.count == 8 && list.preferred == 7);
    CHECK(list.remember(profile("network-2", "replacement")));
    CHECK(list.count == 8 && list.preferred == 2 && list.find("network-2") == 2);
    CHECK(std::strcmp(list.items[2].password, "replacement") == 0);
    CHECK(list.find(nullptr) == -1 && list.find("absent") == -1);
}
static void forgetting_compacts_clears_secrets_and_preserves_preference() {
    WifiProfiles list;
    for (auto name : {"a", "b", "c"}) CHECK(list.remember(profile(name)));
    CHECK(!list.forget(3) && list.count == 3);
    CHECK(list.forget(0) && list.count == 2 && list.preferred == 1);
    CHECK(std::strcmp(list.items[0].ssid, "b") == 0 && list.items[2].password[0] == 0);
    CHECK(list.forget(1) && list.preferred == 0);
    CHECK(list.forget(0) && list.count == 0 && list.preferred == 0 && list.valid());
    CHECK(list.items[0].ssid[0] == 0 && list.items[0].password[0] == 0);
}
static void malformed_inputs_never_mutate_a_valid_collection() {
    WifiProfiles list;
    CHECK(list.remember(profile("keep")));
    for (unsigned i = 0; i < 3; ++i) {
        auto bad = profile("new");
        if (i == 0) std::fill(std::begin(bad.ssid), std::end(bad.ssid), 'x');
        if (i == 1) std::fill(std::begin(bad.password), std::end(bad.password), 'x');
        if (i == 2) bad.ssid[0] = 0;
        CHECK(!list.remember(bad));
        CHECK(list.count == 1 && list.find("keep") == 0);
    }
    auto bad = list; bad.count = 9; CHECK(!bad.valid() && !bad.forget(0));
    bad = list; bad.preferred = 1; CHECK(!bad.valid());
    bad = list; bad.items[1] = bad.items[0]; bad.count = 2; CHECK(!bad.valid());
    bad = {}; bad.preferred = 1; CHECK(!bad.valid());
}
static void missing_and_failed_loads_clear_output() {
    MemoryBlob port; WifiSettingsStore store(port); WifiProfiles out;
    CHECK(out.remember(profile("old")));
    CHECK(store.load(out) == Result::Missing && out.count == 0 && out.items[0].password[0] == 0);
    CHECK(out.remember(profile("old"))); port.readResult = Result::Io;
    CHECK(store.load(out) == Result::Io && out.count == 0 && out.items[0].password[0] == 0);
}
static void canonical_record_roundtrips_boundary_sizes_and_empty_collection() {
    MemoryBlob port; WifiSettingsStore store(port); WifiProfiles list;
    CHECK(list.remember(profile("12345678901234567890123456789012", std::string(64, 'a').c_str())));
    CHECK(list.remember(profile("open", "")));
    CHECK(store.save(list) == Result::Ok && port.bytes.size() == 792);
    const std::uint8_t prefix[]{'C','S','W','2',1,2,1,0};
    CHECK(std::equal(std::begin(prefix), std::end(prefix), port.bytes.begin()));
    CHECK(port.bytes[8 + 32] == 0 && port.bytes[8 + 33 + 64] == 0);
    WifiProfiles out; CHECK(store.load(out) == Result::Ok);
    CHECK(out.count == 2 && out.preferred == 1 && std::strlen(out.items[0].ssid) == 32);
    CHECK(std::strlen(out.items[0].password) == 64 && out.items[1].password[0] == 0);
    CHECK(store.save(out) == Result::Ok && port.writes == 1 && port.commits == 1);
    CHECK(out.forget(1) && out.forget(0));
    CHECK(store.save(out) == Result::Ok && store.load(out) == Result::Ok && out.count == 0);
}
static void corrupt_and_incompatible_records_cannot_be_loaded_or_overwritten() {
    MemoryBlob baseline; WifiSettingsStore original(baseline); WifiProfiles list;
    CHECK(list.remember(profile("one")) && list.remember(profile("two")));
    CHECK(original.save(list) == Result::Ok);
    for (unsigned i = 0; i < 12; ++i) {
        MemoryBlob port; port.bytes = baseline.bytes;
        if (i == 0) port.bytes.pop_back();
        if (i == 1) port.bytes.push_back(0);
        if (i == 2) port.bytes[0] = 0;
        if (i == 3) port.bytes[4] = 2;
        if (i == 4) port.bytes[5] = 9;
        if (i == 5) port.bytes[6] = 2;
        if (i == 6) port.bytes[7] = 1;
        if (i == 7) std::fill(port.bytes.begin() + 8, port.bytes.begin() + 41, 'x');
        if (i == 8) std::fill(port.bytes.begin() + 41, port.bytes.begin() + 106, 'x');
        if (i == 9) std::copy_n(port.bytes.begin() + 8, 33, port.bytes.begin() + 106);
        if (i == 10) port.bytes.back() = 1; // unused slot
        if (i == 11) port.bytes[8 + 20] = 1; // after SSID terminator
        WifiSettingsStore store(port); WifiProfiles out = list;
        const auto result = i == 3 ? Result::Incompatible : Result::Corrupt;
        CHECK(store.load(out) == result && out.count == 0 && out.items[0].password[0] == 0);
        CHECK(store.save(list) == result && port.writes == 0);
    }
}
static void invalid_drafts_do_not_touch_storage() {
    MemoryBlob port; WifiSettingsStore store(port); WifiProfiles list;
    list.count = 1;
    CHECK(store.save(list) == Result::InvalidInput && port.reads == 0 && port.writes == 0);
}
static void failures_never_claim_success_or_rollback() {
    WifiProfiles list; CHECK(list.remember(profile("one")));
    MemoryBlob port; WifiSettingsStore store(port);
    port.writeResult = Result::WriteFailed;
    CHECK(store.save(list) == Result::WriteFailed && port.commits == 0);
    port.writeResult = Result::Ok; port.commitResult = Result::CommitFailed;
    CHECK(store.save(list) == Result::CommitFailed && port.bytes.empty());
    for (int offset : {0,7,8,40,41,105,791}) {
        MemoryBlob changed; changed.flip = offset; WifiSettingsStore uncertain(changed);
        CHECK(uncertain.save(list) == Result::VerifyFailed && !changed.bytes.empty());
    }
    MemoryBlob failedRead; failedRead.badReadback = true; WifiSettingsStore uncertain(failedRead);
    CHECK(uncertain.save(list) == Result::VerifyFailed && !failedRead.bytes.empty());
}
static void prior_io_failure_preserves_the_existing_record() {
    MemoryBlob port; port.readResult = Result::Io;
    WifiSettingsStore store(port); WifiProfiles list;
    CHECK(list.remember(profile("one")));
    CHECK(store.save(list) == Result::Io && port.writes == 0 && port.commits == 0);
}
int main() {
    eight_profiles_replace_without_growing_and_reject_a_ninth();
    forgetting_compacts_clears_secrets_and_preserves_preference();
    malformed_inputs_never_mutate_a_valid_collection();
    missing_and_failed_loads_clear_output();
    canonical_record_roundtrips_boundary_sizes_and_empty_collection();
    corrupt_and_incompatible_records_cannot_be_loaded_or_overwritten();
    invalid_drafts_do_not_touch_storage();
    failures_never_claim_success_or_rollback();
    prior_io_failure_preserves_the_existing_record();
    std::puts("Wi-Fi settings: 9 profile/persistence scenarios passed.");
}
