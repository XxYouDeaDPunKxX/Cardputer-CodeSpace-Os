#include "csos/pen_calibration.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> bytes,pending;
    bool failCommit=false,failVerify=false;unsigned writes=0;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=bytes.size();if(!size)return BlobResult::Missing;
        CHECK(size<=capacity);std::copy(bytes.begin(),bytes.end(),out);
        if(failVerify)out[0]^=1;
        return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override {
        ++writes;pending.assign(in,in+size);return BlobResult::Ok;
    }
    BlobResult commit() override { if(failCommit)return BlobResult::CommitFailed;bytes=pending;return BlobResult::Ok; }
};
static void capture(PenCalibration& run,bool degenerate=false,unsigned checkYOffset=0) {
    const auto view=run.view();CHECK(view.target && view.total);
    // Hand-derived inverse: screen x=(raw y-600)/9, y=(raw x-500)/12.
    const RawTouch raw{true,std::uint16_t(degenerate?1000:500+12*view.crosshair.y+checkYOffset),
        std::uint16_t(degenerate?1000:600+9*view.crosshair.x),300,true};
    for(unsigned i=0;i<99;++i)CHECK(run.sample(raw,view.target)==(i==98));
    CHECK(run.view().acquired);
    CHECK(!run.sample({},view.target));CHECK(!run.sample({},view.target));
    CHECK(run.sample({},view.target));
}
static void finish(PenCalibration& run) { for(unsigned i=0;i<17;++i)capture(run); }
int main() {
    Memory memory;CalibrationStore store(memory);PenCalibration run(store,{320,240,1});AffineCalibration map{1,2,3,4,5,6};
    CHECK(run.view().stage==PenCalibrationStage::Idle && !run.view().target);
    CHECK(!run.acceptedMap(map) && map.a==0);
    CHECK(run.save(run.view().run)==BlobResult::InvalidInput && !memory.writes);
    run.begin();const auto first=run.view();CHECK(first.stage==PenCalibrationStage::Fitting && first.target);
    const CalibrationPoint fitTargets[]={{16,16},{160,16},{303,16},{16,120},{160,120},{303,120},{16,223},{160,223},{303,223}};
    for(unsigned i=0;i<9;++i) {
        const auto view=run.view();CHECK(view.position==i && view.total==9);
        CHECK(view.crosshair.x==fitTargets[i].x && view.crosshair.y==fitTargets[i].y);
        capture(run);CHECK(!memory.writes && !run.acceptedMap(map));
    }
    CHECK(run.view().stage==PenCalibrationStage::Checking && run.view().errors.count==0);
    const CalibrationPoint checkTargets[]={{8,8},{160,8},{311,8},{311,120},{311,231},{160,231},{8,231},{8,120}};
    for(unsigned i=0;i<8;++i) {
        const auto view=run.view();CHECK(view.position==i && view.total==8);
        CHECK(view.crosshair.x==checkTargets[i].x && view.crosshair.y==checkTargets[i].y);
        capture(run);CHECK(!memory.writes && !run.acceptedMap(map));
    }
    CHECK(run.view().stage==PenCalibrationStage::Review && !run.view().target);
    CHECK(run.view().errors.count==8 && run.view().errors.rms<1e-8 && run.view().errors.maximum<1e-8);
    memory.failCommit=true;CHECK(run.save(run.view().run)==BlobResult::CommitFailed);
    CHECK(run.view().stage==PenCalibrationStage::Review && run.view().saveResult==BlobResult::CommitFailed);
    CHECK(memory.bytes.empty() && !run.acceptedMap(map));
    memory.failCommit=false;CHECK(run.save(run.view().run)==BlobResult::Ok);
    CHECK(run.view().stage==PenCalibrationStage::Saved && run.acceptedMap(map));
    CalibrationPoint projected;CHECK(projectCalibration(map,{1940,2040},projected));
    CHECK(std::fabs(projected.x-160)<1e-8 && std::fabs(projected.y-120)<1e-8);
    CHECK(store.load({320,240,1},map)==BlobResult::Ok);
    const auto saved=memory.bytes;const auto writes=memory.writes;
    CHECK(run.save(run.view().run)==BlobResult::Ok && memory.writes==writes);
    run.discard(run.view().run);CHECK(run.view().stage==PenCalibrationStage::Saved && memory.bytes==saved);
    run.begin();const auto newer=run.view().target;CHECK(newer!=first.target);
    for(unsigned i=0;i<99;++i)CHECK(!run.sample({true,1000,2000,300,true},first.target));
    CHECK(!run.view().acquired && run.view().position==0);
    capture(run);CHECK(run.view().target!=newer && run.view().position==1);
    for(unsigned i=0;i<99;++i)CHECK(!run.sample({true,1000,2000,300,true},newer));
    CHECK(!run.view().acquired && run.view().position==1);
    run.discard(run.view().run);CHECK(run.view().stage==PenCalibrationStage::Discarded && !run.view().target);
    CHECK(memory.bytes==saved && memory.writes==writes);
    run.begin();const auto retry=run.view().target;
    CHECK(!run.sample({true,1000,2000,300,true},retry));
    CHECK(!run.sample({},retry) && !run.sample({},retry));
    CHECK(run.sample({},retry) && run.view().retry && run.view().position==0);
    capture(run);CHECK(run.view().position==1 && !run.view().retry);
    run.begin();for(unsigned i=0;i<9;++i)capture(run,true);
    CHECK(run.view().stage==PenCalibrationStage::FitFailed && !run.view().target);
    CHECK(run.save(run.view().run)==BlobResult::InvalidInput && !run.acceptedMap(map) && memory.writes==writes);
    run.begin();finish(run);CHECK(run.view().stage==PenCalibrationStage::Review);
    CHECK(run.save(first.run)==BlobResult::InvalidInput && !run.discard(first.run));
    CHECK(run.view().stage==PenCalibrationStage::Review && memory.bytes==saved && memory.writes==writes);
    run.discard(run.view().run);CHECK(run.view().stage==PenCalibrationStage::Discarded && memory.bytes==saved && memory.writes==writes);
    Memory verified;CalibrationStore verifiedStore(verified);PenCalibration verifyRun(verifiedStore,{320,240,1});
    verifyRun.begin();finish(verifyRun);verified.failVerify=true;
    CHECK(verifyRun.save(verifyRun.view().run)==BlobResult::VerifyFailed);
    CHECK(verifyRun.view().stage==PenCalibrationStage::Review && !verifyRun.acceptedMap(map));
    verified.failVerify=false;CHECK(verifyRun.save(verifyRun.view().run)==BlobResult::Ok && verifyRun.acceptedMap(map));
    PenCalibration badGeometry(verifiedStore,{240,320,1});badGeometry.begin();
    CHECK(badGeometry.view().stage==PenCalibrationStage::FitFailed && !badGeometry.view().target);
    CHECK(badGeometry.save(badGeometry.view().run)==BlobResult::InvalidInput);
    Memory independent;CalibrationStore independentStore(independent);PenCalibration measured(independentStore,{320,240,1});
    measured.begin();for(unsigned i=0;i<9;++i)capture(measured);
    for(unsigned i=0;i<8;++i)capture(measured,false,120);
    CHECK(measured.view().stage==PenCalibrationStage::Review && measured.view().errors.count==8);
    CHECK(std::fabs(measured.view().errors.rms-10)<1e-8 && std::fabs(measured.view().errors.maximum-10)<1e-8);
    CHECK(!independent.writes && !measured.acceptedMap(map));
    // Error is displayed for the source manual decision, never an invented cutoff.
    CHECK(measured.save(measured.view().run)==BlobResult::Ok && measured.acceptedMap(map));
    std::puts("PASS pen9/check8 source targets, independent review, stale observations, retry, fit failure and explicit verified save/discard");
}
