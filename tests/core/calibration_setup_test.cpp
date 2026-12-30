#include "csos/calibration_setup.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> bytes,pending;unsigned reads=0,writes=0;bool fail=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        ++reads;size=bytes.size();if(!size)return BlobResult::Missing;
        CHECK(size<=capacity);std::copy(bytes.begin(),bytes.end(),out);return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override {++writes;pending.assign(in,in+size);return BlobResult::Ok;}
    BlobResult commit() override {if(fail)return BlobResult::CommitFailed;bytes=pending;return BlobResult::Ok;}
};
static LocalKey key(Key value,KeyEdge edge=KeyEdge::Down) {LocalKey out;out.event={0,value,edge};return out;}
static CalibrationOutcome press(CalibrationSetup& setup,Key value) {return setup.accept(key(value),setup.view());}
static void finish(CalibrationSetup& setup) {
    for(unsigned n=0;n<17;++n) {
        const auto v=setup.view();CHECK(!v.offer && v.pen.target);
        RawTouch raw{true,std::uint16_t(500+12*v.pen.crosshair.y),std::uint16_t(600+9*v.pen.crosshair.x),300,true};
        for(unsigned i=0;i<99;++i)CHECK(setup.sample(raw,v.pen.target)==(i==98));
        CHECK(!setup.sample({},v.pen.target) && !setup.sample({},v.pen.target));CHECK(setup.sample({},v.pen.target));
    }
    CHECK(setup.view().pen.stage==PenCalibrationStage::Review);
}
int main() {
    Memory memory;CalibrationStore store(memory);CalibrationSetup setup(store,{320,240,1});AffineCalibration map;
    CHECK(!memory.reads && !setup.active() && !setup.map(map));
    CHECK(setup.load()==BlobResult::Missing && setup.requestConnect() && setup.view().offer);
    const auto first=setup.view();CHECK(first.connectRequested && !first.skipSelected);
    CHECK(press(setup,Key::Tab)==CalibrationOutcome::None && setup.view().skipSelected);
    CHECK(setup.accept(key(Key::Enter),first)==CalibrationOutcome::None && setup.active());
    CHECK(press(setup,Key::Enter)==CalibrationOutcome::OpenDesktop && !setup.active() && !setup.map(map));
    CHECK(!setup.requestConnect() && !memory.writes);
    CalibrationSetup reboot(store,{320,240,1});CHECK(reboot.load()==BlobResult::Missing && reboot.requestConnect());
    CHECK(press(reboot,Key::Enter)==CalibrationOutcome::None && !reboot.view().offer);
    auto old=reboot.view();CHECK(old.pen.stage==PenCalibrationStage::Fitting);
    CHECK(press(reboot,Key::R)==CalibrationOutcome::None && reboot.view().pen.run!=old.pen.run);
    CHECK(!reboot.sample({true,1000,2000,300,true},old.pen.target));
    finish(reboot);memory.fail=true;
    CHECK(press(reboot,Key::Enter)==CalibrationOutcome::None && reboot.active() && !reboot.map(map));
    CHECK(reboot.view().pen.saveResult==BlobResult::CommitFailed);
    memory.fail=false;CHECK(press(reboot,Key::Enter)==CalibrationOutcome::Home && !reboot.active() && reboot.map(map));
    CHECK(!reboot.requestConnect());const auto saved=memory.bytes;const auto writes=memory.writes;
    CalibrationSetup validBoot(store,{320,240,1});CHECK(validBoot.load()==BlobResult::Ok && !validBoot.requestConnect());
    CHECK(validBoot.beginManual() && validBoot.active() && !validBoot.view().offer && !validBoot.view().connectRequested);
    CHECK(validBoot.map(map));const auto accepted=map;
    CHECK(press(validBoot,Key::Option)==CalibrationOutcome::None && validBoot.view().offer);
    CHECK(validBoot.map(map) && map.a==accepted.a && memory.bytes==saved && memory.writes==writes);
    CHECK(press(validBoot,Key::Tab)==CalibrationOutcome::None);
    CHECK(press(validBoot,Key::Enter)==CalibrationOutcome::Home && !validBoot.active());
    CHECK(validBoot.beginManual());finish(validBoot);
    CHECK(press(validBoot,Key::Option)==CalibrationOutcome::None && validBoot.view().offer);
    CHECK(memory.bytes==saved && memory.writes==writes && validBoot.map(map));
    CHECK(validBoot.accept(key(Key::None,KeyEdge::Reset),{})==CalibrationOutcome::Home && !validBoot.active());
    Memory corrupt;corrupt.bytes.resize(64);CalibrationStore corruptStore(corrupt);CalibrationSetup repair(corruptStore,{320,240,1});
    CHECK(repair.load()==BlobResult::Corrupt && !repair.map(map) && repair.requestConnect());
    CHECK(repair.view().storage==BlobResult::Corrupt && !corrupt.writes);
    CHECK(press(repair,Key::Tab)==CalibrationOutcome::None && press(repair,Key::Enter)==CalibrationOutcome::OpenDesktop);
    CHECK(!repair.requestConnect() && !repair.map(map) && !corrupt.writes);
    CHECK(repair.beginManual());finish(repair);
    const auto reviewed=repair.view();
    CHECK(press(repair,Key::Enter)==CalibrationOutcome::None && repair.view().replaceDamaged);
    CHECK(repair.active() && !repair.map(map) && !corrupt.writes);
    CHECK(repair.accept(key(Key::Enter),reviewed)==CalibrationOutcome::None && !corrupt.writes);
    CHECK(press(repair,Key::Option)==CalibrationOutcome::None && !repair.view().replaceDamaged && !repair.view().offer);
    CHECK(press(repair,Key::Enter)==CalibrationOutcome::None && repair.view().replaceDamaged && !corrupt.writes);
    corrupt.fail=true;
    CHECK(press(repair,Key::Enter)==CalibrationOutcome::None && repair.view().replaceDamaged && !repair.map(map));
    CHECK(repair.view().pen.saveResult==BlobResult::CommitFailed && corrupt.writes==1);
    corrupt.fail=false;
    CHECK(press(repair,Key::Enter)==CalibrationOutcome::Home && repair.map(map) && !repair.active());
    CHECK(corrupt.writes==2 && corruptStore.load({320,240,1},map)==BlobResult::Ok);
    CHECK(setup.beginManual());CHECK(setup.accept(key(Key::Enter),first)==CalibrationOutcome::None && !setup.view().offer);
    Memory fastMemory;CalibrationStore fastStore(fastMemory);CalibrationSetup fast(fastStore,{320,240,1});
    CHECK(fast.load()==BlobResult::Missing && fast.beginManual());
    auto painting=fast.view();
    for(unsigned i=0;i<99;++i)fast.sample({true,1000,2000,300,true},painting.pen.target);
    CHECK(fast.view().revision!=painting.revision && fast.view().pen.acquired);
    CHECK(fast.accept(key(Key::R),painting)==CalibrationOutcome::None && fast.view().pen.run!=painting.pen.run);
    painting=fast.view();
    for(unsigned i=0;i<99;++i)fast.sample({true,1000,2000,300,true},painting.pen.target);
    CHECK(fast.accept(key(Key::Option),painting)==CalibrationOutcome::None && fast.view().offer && !fastMemory.writes);
    std::puts("PASS once-per-boot calibration offer, explicit fallback, direct menu, stale views, repeat, preserved map and verified saveHome/discardOffer");
}
