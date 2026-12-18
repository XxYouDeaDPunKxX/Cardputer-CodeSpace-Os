#include "csos/external_display.hpp"

#include <array>
#include <climits>
#include <cstdlib>
#include <iostream>

#define CHECK(expression) do { if (!(expression)) { \
    std::cerr << "FAIL line " << __LINE__ << ": " << #expression << '\n'; \
    std::exit(1); } } while (false)

using namespace csos;

struct DelayedPort : DisplayPort {
    bool initOk = true, submitOk = true, touchOk = true, closeOk = true, imageOk = true;
    bool active = false, done = false;
    unsigned initialized = 0, submitted = 0, sampled = 0, closed = 0;
    unsigned images = 0, imageEnds = 0;
    RawTouch nextTouch{true, 1234, 2345, 600};
    const std::uint8_t* retained = nullptr;
    bool initialize() override { ++initialized; return initOk; }
    bool beginImage(PixelRegion) override { CHECK(!active); ++images; return imageOk; }
    void endImage() override { CHECK(!active); ++imageEnds; }
    bool submit(PixelRegion, const std::uint8_t* bytes, std::size_t) override {
        CHECK(!active);
        ++submitted;
        if (!submitOk) return false;
        retained = bytes;
        active = true;
        return true;
    }
    bool completed() override {
        if (!active || !done) return false;
        active = false;
        done = false;
        retained = nullptr;
        return true;
    }
    bool readTouch(RawTouch& value) override {
        CHECK(!active);
        ++sampled;
        value = nextTouch;
        return touchOk;
    }
    bool close() override { CHECK(!active); ++closed; return closeOk; }
};

static std::array<std::uint8_t, 4092> pixels{};

static void initialization_and_closed_state_are_explicit() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.present({0, 0, 2, 2}, pixels.data(), 8) == DisplayResult::NotReady);
    CHECK(display.initialize() == DisplayResult::Ok);
    CHECK(display.initialize() == DisplayResult::Ok);
    CHECK(port.initialized == 1);
    CHECK(display.close() == DisplayResult::Ok);
    CHECK(display.close() == DisplayResult::Ok);
    CHECK(port.closed == 1);
    CHECK(display.pollCompletion() == DisplayResult::NotReady);
}

static void invalid_regions_and_payloads_never_reach_the_port() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    for (const auto& region : {PixelRegion{-1,0,1,1}, {0,-1,1,1}, {0,0,0,1},
            {0,0,1,-1}, {320,0,1,1}, {0,240,1,1}, {319,239,2,1},
            {0,239,1,2}, {INT_MAX,0,INT_MAX,1}, {0,0,INT_MAX,INT_MAX}}) {
        CHECK(display.present(region, pixels.data(), 2) == DisplayResult::Invalid);
    }
    CHECK(display.present({0,0,2,2}, nullptr, 8) == DisplayResult::Invalid);
    CHECK(display.present({0,0,2,2}, pixels.data(), 7) == DisplayResult::Invalid);
    CHECK(display.present({0,0,2,2}, pixels.data(), 9) == DisplayResult::Invalid);
    CHECK(display.present({0,0,320,17}, pixels.data(), 10880) == DisplayResult::Invalid);
    CHECK(port.submitted == 0);
    CHECK(display.present({319,239,1,1}, pixels.data(), 2) == DisplayResult::Ok);
}

static void pending_transfer_retains_the_buffer_until_observed_completion() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    CHECK(display.present({0,0,2,2}, pixels.data(), 8) == DisplayResult::Ok);
    CHECK(display.pending());
    CHECK(port.retained == pixels.data());
    CHECK(display.pollCompletion() == DisplayResult::Busy);
    CHECK(display.waitCompletion() == DisplayResult::Busy && display.pending());
    CHECK(display.present({2,0,2,2}, pixels.data(), 8) == DisplayResult::Busy);
    CHECK(display.initialize() == DisplayResult::Busy);
    CHECK(port.submitted == 1);
    port.done = true;
    CHECK(display.pollCompletion() == DisplayResult::Ok);
    CHECK(!display.pending());
    CHECK(port.retained == nullptr);
    CHECK(display.pollCompletion() == DisplayResult::Ok);
    CHECK(display.present({2,0,2,2}, pixels.data(), 8) == DisplayResult::Ok);
}

static void touch_and_close_obey_the_same_completion_gate() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    CHECK(display.present({0,0,2,2}, pixels.data(), 8) == DisplayResult::Ok);
    RawTouch sample{true,1,2,3};
    CHECK(display.readTouch(sample) == DisplayResult::Busy);
    CHECK(!sample.pressed && sample.x == 0 && sample.y == 0 && sample.pressure == 0);
    CHECK(display.close() == DisplayResult::Busy);
    CHECK(port.sampled == 0 && port.closed == 0);
    port.done = true;
    CHECK(display.readTouch(sample) == DisplayResult::Ok);
    CHECK(sample.pressed && sample.x == 1234 && sample.y == 2345);
    CHECK(display.close() == DisplayResult::Ok);
}

static void initialization_failure_requires_explicit_close_before_retry() {
    DelayedPort port;
    port.initOk = false;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Fault);
    CHECK(display.initialize() == DisplayResult::Fault);
    CHECK(port.initialized == 1);
    CHECK(display.close() == DisplayResult::Ok);
    port.initOk = true;
    CHECK(display.initialize() == DisplayResult::Ok);
}

static void submission_failure_is_not_a_pending_or_completed_frame() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    port.submitOk = false;
    CHECK(display.present({0,0,2,2}, pixels.data(), 8) == DisplayResult::Fault);
    CHECK(!display.pending());
    CHECK(display.pollCompletion() == DisplayResult::Fault);
    CHECK(display.close() == DisplayResult::Ok);
}

static void release_invalid_and_failed_touch_cannot_return_a_stale_contact() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    RawTouch sample{true,1,2,3};
    port.nextTouch = {false, 111, 222, 333};
    CHECK(display.readTouch(sample) == DisplayResult::Ok);
    CHECK(!sample.pressed && sample.x == 0 && sample.y == 0 && sample.pressure == 0);
    port.nextTouch = {true, 4096, 10, 600};
    CHECK(display.readTouch(sample) == DisplayResult::Invalid);
    CHECK(!sample.pressed && sample.x == 0);
    port.nextTouch = {true, 10, 4096, 600};
    CHECK(display.readTouch(sample) == DisplayResult::Invalid);
    port.nextTouch = {true, 100, 200, 600};
    port.touchOk = false;
    CHECK(display.readTouch(sample) == DisplayResult::Fault);
    CHECK(!sample.pressed && sample.x == 0 && sample.y == 0);
    CHECK(display.readTouch(sample) == DisplayResult::Fault);
}

static void close_failure_does_not_claim_resources_are_released() {
    DelayedPort port;
    ExternalDisplay display(port);
    CHECK(display.initialize() == DisplayResult::Ok);
    port.closeOk = false;
    CHECK(display.close() == DisplayResult::Fault);
    CHECK(display.initialize() == DisplayResult::Fault);
    port.closeOk = true;
    CHECK(display.close() == DisplayResult::Ok);
    CHECK(display.initialize() == DisplayResult::Ok);
}

static void whole_video_band_has_one_window_and_retains_storage() {
    DelayedPort port; ExternalDisplay display(port); std::array<std::uint8_t,10240> band{};
    CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.present({0,0,320,16},band.data(),band.size())==DisplayResult::Ok);
    CHECK(port.submitted==1 && port.retained==band.data());
    CHECK(display.close()==DisplayResult::Busy && display.pollCompletion()==DisplayResult::Busy);
    port.done=true; CHECK(display.pollCompletion()==DisplayResult::Ok && !port.retained);
    CHECK(display.close()==DisplayResult::Ok);
}
static void contact_without_a_valid_point_is_not_a_release() {
    DelayedPort port; ExternalDisplay display(port); RawTouch sample;
    CHECK(display.initialize()==DisplayResult::Ok);
    port.nextTouch={false,111,222,333,true};
    CHECK(display.readTouch(sample)==DisplayResult::Ok);
    CHECK(sample.contact && !sample.pressed && !sample.x && !sample.y && !sample.pressure);
    port.nextTouch={true,1234,2345,600};
    CHECK(display.readTouch(sample)==DisplayResult::Ok && sample.pressed && sample.contact);
    CHECK(display.present({0,0,2,2},pixels.data(),8)==DisplayResult::Ok);
    CHECK(display.readTouch(sample)==DisplayResult::Busy && !sample.contact && !sample.pressed);
    port.done=true;port.nextTouch={};
    CHECK(display.readTouch(sample)==DisplayResult::Ok && !sample.contact && !sample.pressed);
    port.nextTouch={true,4096,10,600,true};
    CHECK(display.readTouch(sample)==DisplayResult::Invalid && !sample.contact && !sample.pressed);
    port.touchOk=false;
    CHECK(display.readTouch(sample)==DisplayResult::Fault && !sample.contact && !sample.pressed);
}
static void image_bands_are_contiguous_and_end_only_after_final_completion() {
    DelayedPort port; ExternalDisplay display(port);
    CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.beginImage({10,20,16,32})==DisplayResult::Ok && port.images==1);
    CHECK(display.beginImage({10,20,16,32})==DisplayResult::Busy && port.images==1);
    CHECK(display.endImage()==DisplayResult::Invalid && !port.imageEnds);
    CHECK(display.present({10,20,16,16},pixels.data(),512)==DisplayResult::Ok);
    CHECK(display.endImage()==DisplayResult::Busy && display.abortImage()==DisplayResult::Busy);
    CHECK(display.beginImage({0,0,16,16})==DisplayResult::Busy && port.images==1);
    port.done=true; CHECK(display.pollCompletion()==DisplayResult::Ok);
    for(PixelRegion r: {PixelRegion{10,35,16,16},{10,37,16,15},{11,36,16,16},
                       {10,36,15,16},{10,36,16,17}})
        CHECK(display.present(r,pixels.data(),std::size_t(r.width)*r.height*2)==DisplayResult::Invalid);
    CHECK(port.submitted==1 && display.endImage()==DisplayResult::Invalid);
    CHECK(display.present({10,36,16,16},pixels.data(),512)==DisplayResult::Ok);
    CHECK(display.endImage()==DisplayResult::Busy);
    port.done=true;CHECK(display.pollCompletion()==DisplayResult::Ok);
    CHECK(display.endImage()==DisplayResult::Ok && port.imageEnds==1);
    CHECK(display.endImage()==DisplayResult::Invalid && display.abortImage()==DisplayResult::Ok);
    CHECK(display.present({0,0,2,2},pixels.data(),8)==DisplayResult::Ok);
    port.done=true;CHECK(display.pollCompletion()==DisplayResult::Ok);
    CHECK(display.close()==DisplayResult::Ok);
}
static void image_bounds_and_setup_failure_do_not_submit_pixels() {
    DelayedPort port; ExternalDisplay display(port);
    CHECK(display.beginImage({0,0,320,240})==DisplayResult::NotReady);
    CHECK(display.initialize()==DisplayResult::Ok);
    for(PixelRegion r: {PixelRegion{-1,0,1,1},{0,-1,1,1},{0,0,0,1},{0,0,1,0},
                       {319,239,2,1},{0,239,1,2},{INT_MAX,0,INT_MAX,1}})
        CHECK(display.beginImage(r)==DisplayResult::Invalid);
    CHECK(!port.images && !port.submitted);
    CHECK(display.beginImage({0,0,320,240})==DisplayResult::Ok);
    CHECK(display.abortImage()==DisplayResult::Ok && port.imageEnds==1);
    port.imageOk=false;
    CHECK(display.beginImage({319,239,1,1})==DisplayResult::Fault && !display.pending());
    CHECK(display.abortImage()==DisplayResult::Ok && port.imageEnds==1);
    CHECK(display.close()==DisplayResult::Ok && !port.submitted);
}
static void incomplete_image_cleanup_waits_and_clears_the_next_owners_state() {
    DelayedPort port; ExternalDisplay display(port);
    CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.beginImage({0,0,16,32})==DisplayResult::Ok);
    CHECK(display.present({0,0,16,16},pixels.data(),512)==DisplayResult::Ok);
    CHECK(display.close()==DisplayResult::Busy && !port.imageEnds && port.retained==pixels.data());
    port.done=true;CHECK(display.close()==DisplayResult::Ok && port.imageEnds==1);
    CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.beginImage({0,0,16,32})==DisplayResult::Ok);
    CHECK(display.present({0,0,16,16},pixels.data(),512)==DisplayResult::Ok);
    port.done=true;CHECK(display.pollCompletion()==DisplayResult::Ok);
    port.submitOk=false;
    CHECK(display.present({0,16,16,16},pixels.data(),512)==DisplayResult::Fault && !display.pending());
    CHECK(display.endImage()==DisplayResult::Fault);
    CHECK(display.abortImage()==DisplayResult::Ok && port.imageEnds==2);
    CHECK(display.close()==DisplayResult::Ok);
    port.submitOk=true;CHECK(display.initialize()==DisplayResult::Ok);
    CHECK(display.present({0,0,2,2},pixels.data(),8)==DisplayResult::Ok);
    port.done=true;CHECK(display.close()==DisplayResult::Ok);
}
int main() {
    initialization_and_closed_state_are_explicit();
    invalid_regions_and_payloads_never_reach_the_port();
    pending_transfer_retains_the_buffer_until_observed_completion();
    touch_and_close_obey_the_same_completion_gate();
    initialization_failure_requires_explicit_close_before_retry();
    submission_failure_is_not_a_pending_or_completed_frame();
    release_invalid_and_failed_touch_cannot_return_a_stale_contact();
    close_failure_does_not_claim_resources_are_released();
    whole_video_band_has_one_window_and_retains_storage();
    contact_without_a_valid_point_is_not_a_release();
    image_bands_are_contiguous_and_end_only_after_final_completion();
    image_bounds_and_setup_failure_do_not_submit_pixels();
    incomplete_image_cleanup_waits_and_clears_the_next_owners_state();
    std::cout << "External display: 13 ownership scenarios passed.\n";
}
