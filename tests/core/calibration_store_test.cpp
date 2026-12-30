#include "csos/calibration_store.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
    std::exit(1); } } while (false)

using namespace csos;
using Result = CalibrationStoreResult;
static constexpr CalibrationGeometry geometry{320,240,1};
static const AffineCalibration accepted{0.125,0.015625,-30,-0.03125,0.0625,12};

struct BlobStorage : CalibrationBlobPort {
    std::vector<std::uint8_t> durable, staged;
    Result readResult = Result::Ok, writeResult = Result::Ok, commitResult = Result::Ok;
    unsigned reads = 0, writes = 0, commits = 0;
    bool failVerificationRead = false;
    int corruptAfterCommit = -1;
    Result read(std::uint8_t* out, std::size_t capacity, std::size_t& size) override {
        ++reads;
        size = 0;
        if (readResult != Result::Ok) return readResult;
        if (failVerificationRead && commits) return Result::Io;
        if (durable.empty()) return Result::Missing;
        size = durable.size();
        if (size > capacity) return Result::Corrupt;
        std::copy(durable.begin(), durable.end(), out);
        return Result::Ok;
    }
    Result write(const std::uint8_t* bytes, std::size_t size) override {
        ++writes;
        if (writeResult != Result::Ok) return writeResult;
        staged.assign(bytes, bytes + size);
        return Result::Ok;
    }
    Result commit() override {
        ++commits;
        if (commitResult != Result::Ok) return commitResult;
        durable = staged;
        if (corruptAfterCommit >= 0) durable[corruptAfterCommit] ^= 1;
        return Result::Ok;
    }
};

static void missing_and_invalid_reads_clear_output() {
    BlobStorage port;
    CalibrationStore store(port);
    AffineCalibration out = accepted;
    CHECK(store.load(geometry, out) == Result::Missing);
    CHECK(out.a == 0 && out.b == 0 && out.c == 0 && out.d == 0 && out.e == 0 && out.f == 0);
    port.readResult = Result::Io;
    out = accepted;
    CHECK(store.load(geometry, out) == Result::Io);
    CHECK(out.a == 0 && out.f == 0);
}

static void accepted_record_is_explicit_and_all_coefficients_roundtrip() {
    BlobStorage port;
    CalibrationStore store(port);
    CHECK(store.saveAccepted(geometry, accepted) == Result::Ok);
    CHECK(port.writes == 1 && port.commits == 1 && port.reads == 2);
    CHECK(port.durable.size() == 64);
    const std::uint8_t prefix[]{'C','S','C','2',1,0,0x40,1,0xF0,0,1,1,0,0,0,0};
    CHECK(std::equal(std::begin(prefix), std::end(prefix), port.durable.begin()));
    const std::uint8_t oneEighth[]{0,0,0,0,0,0,0xC0,0x3F};
    CHECK(std::equal(std::begin(oneEighth), std::end(oneEighth), port.durable.begin() + 16));
    AffineCalibration out;
    CHECK(store.load(geometry, out) == Result::Ok);
    CHECK(out.a == accepted.a && out.b == accepted.b && out.c == accepted.c);
    CHECK(out.d == accepted.d && out.e == accepted.e && out.f == accepted.f);
    CHECK(store.saveAccepted(geometry, accepted) == Result::Ok);
    CHECK(port.writes == 1 && port.commits == 1);
}

static void incompatible_records_are_preserved_without_writing() {
    BlobStorage baseline;
    CalibrationStore original(baseline);
    CHECK(original.saveAccepted(geometry, accepted) == Result::Ok);
    for (auto changed : {CalibrationGeometry{240,320,1}, {320,240,3}}) {
        AffineCalibration out = accepted;
        CHECK(original.load(changed, out) == Result::Incompatible);
        CHECK(out.a == 0 && out.f == 0);
        CHECK(original.saveAccepted(changed, accepted) == Result::Incompatible);
        CHECK(baseline.writes == 1);
    }
    for (int offset : {4,11}) {
        BlobStorage port;
        port.durable = baseline.durable;
        port.durable[offset] = 2;
        CalibrationStore store(port);
        AffineCalibration out = accepted;
        CHECK(store.load(geometry, out) == Result::Incompatible);
        CHECK(store.saveAccepted(geometry, accepted) == Result::Incompatible);
        CHECK(port.writes == 0);
    }
}

static void corrupt_shapes_headers_and_models_cannot_be_loaded_or_overwritten() {
    BlobStorage baseline;
    CalibrationStore original(baseline);
    CHECK(original.saveAccepted(geometry, accepted) == Result::Ok);
    for (unsigned variant = 0; variant < 6; ++variant) {
        BlobStorage port;
        port.durable = baseline.durable;
        if (variant == 0) port.durable.pop_back();
        if (variant == 1) port.durable.push_back(0);
        if (variant == 2) port.durable[0] = 0;
        if (variant == 3) port.durable[12] = 1;
        if (variant == 4) {
            std::fill(port.durable.begin() + 16, port.durable.begin() + 24, 0);
            port.durable[22] = 0xF0; port.durable[23] = 0x7F; // +infinity
        }
        if (variant == 5) std::fill(port.durable.begin() + 16, port.durable.end(), 0);
        CalibrationStore store(port);
        AffineCalibration out = accepted;
        CHECK(store.load(geometry, out) == Result::Corrupt);
        CHECK(out.a == 0 && out.f == 0);
        CHECK(store.saveAccepted(geometry, accepted) == Result::Corrupt);
        CHECK(port.writes == 0);
    }
}

static void invalid_accepted_input_does_not_touch_storage() {
    BlobStorage port;
    CalibrationStore store(port);
    CHECK(store.saveAccepted({0,240,1}, accepted) == Result::InvalidInput);
    CHECK(store.saveAccepted({320,240,4}, accepted) == Result::InvalidInput);
    CHECK(store.saveAccepted(geometry, {}) == Result::InvalidInput);
    auto nonfinite = accepted;
    nonfinite.b = std::numeric_limits<double>::quiet_NaN();
    CHECK(store.saveAccepted(geometry, nonfinite) == Result::InvalidInput);
    CHECK(port.reads == 0 && port.writes == 0 && port.commits == 0);
}

static void write_and_commit_failures_are_distinct_from_success() {
    BlobStorage port;
    CalibrationStore store(port);
    port.writeResult = Result::WriteFailed;
    CHECK(store.saveAccepted(geometry, accepted) == Result::WriteFailed);
    CHECK(port.commits == 0 && port.durable.empty());
    port.writeResult = Result::Ok;
    port.commitResult = Result::CommitFailed;
    CHECK(store.saveAccepted(geometry, accepted) == Result::CommitFailed);
    CHECK(port.commits == 1);
}

static void verification_checks_the_whole_record_and_reports_uncertain_durability() {
    for (int offset : {0,24,32,40,48,63}) {
        BlobStorage port;
        port.corruptAfterCommit = offset;
        CalibrationStore store(port);
        CHECK(store.saveAccepted(geometry, accepted) == Result::VerifyFailed);
        CHECK(port.writes == 1 && port.commits == 1);
    }
    BlobStorage port;
    port.failVerificationRead = true;
    CalibrationStore store(port);
    CHECK(store.saveAccepted(geometry, accepted) == Result::VerifyFailed);
    CHECK(!port.durable.empty()); // A failed reread does not promise rollback.
}

static void existing_read_failure_cannot_be_silently_replaced() {
    BlobStorage port;
    port.readResult = Result::Io;
    CalibrationStore store(port);
    CHECK(store.saveAccepted(geometry, accepted) == Result::Io);
    CHECK(port.writes == 0 && port.commits == 0);
}

static void confirmed_replacement_is_limited_to_damaged_calibration() {
    BlobStorage baseline;CalibrationStore original(baseline);
    CHECK(original.saveAccepted(geometry,accepted)==Result::Ok);
    for(unsigned variant=0;variant<4;++variant) {
        BlobStorage port;port.durable=baseline.durable;
        if(variant==0)port.durable.pop_back();
        if(variant==1)port.durable.push_back(0);
        if(variant==2)port.durable[0]=0;
        if(variant==3)std::fill(port.durable.begin()+16,port.durable.end(),0);
        CalibrationStore store(port);AffineCalibration out;
        CHECK(store.saveAccepted(geometry,accepted)==Result::Corrupt && !port.writes);
        CHECK(store.saveAccepted(geometry,accepted,CalibrationSavePolicy::ReplaceDamaged)==Result::Ok);
        CHECK(port.writes==1 && port.commits==1 && store.load(geometry,out)==Result::Ok && out.a==accepted.a);
    }
    for(unsigned variant=0;variant<4;++variant) {
        BlobStorage port;CalibrationStore store(port);
        if(variant==0)port.readResult=Result::Io;
        if(variant==1){port.durable=baseline.durable;port.durable[4]=2;}
        if(variant==2)port.durable=baseline.durable;
        auto candidate=accepted;candidate.c+=1;
        const auto expected=variant==0?Result::Io:variant==1?Result::Incompatible:Result::InvalidInput;
        CHECK(store.saveAccepted(geometry,candidate,CalibrationSavePolicy::ReplaceDamaged)==expected);
        CHECK(!port.writes && !port.commits);
    }
    BlobStorage uncertain;uncertain.durable.resize(64);CalibrationStore recovery(uncertain);
    uncertain.failVerificationRead=true;
    CHECK(recovery.saveAccepted(geometry,accepted,CalibrationSavePolicy::ReplaceDamaged)==Result::VerifyFailed);
    CHECK(uncertain.writes==1 && uncertain.commits==1);
    uncertain.failVerificationRead=false;
    CHECK(recovery.saveAccepted(geometry,accepted,CalibrationSavePolicy::ReplaceDamaged)==Result::Ok);
    CHECK(uncertain.writes==1 && uncertain.commits==1); // Verify exact candidate, do not rewrite it.
}
int main() {
    confirmed_replacement_is_limited_to_damaged_calibration();
    missing_and_invalid_reads_clear_output();
    accepted_record_is_explicit_and_all_coefficients_roundtrip();
    incompatible_records_are_preserved_without_writing();
    corrupt_shapes_headers_and_models_cannot_be_loaded_or_overwritten();
    invalid_accepted_input_does_not_touch_storage();
    write_and_commit_failures_are_distinct_from_success();
    verification_checks_the_whole_record_and_reports_uncertain_durability();
    existing_read_failure_cannot_be_silently_replaced();
    std::cout << "Calibration store: 9 persistence/recovery scenarios passed.\n";
}
