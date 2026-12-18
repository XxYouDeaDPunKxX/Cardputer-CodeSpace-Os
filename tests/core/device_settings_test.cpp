#include "csos/device_settings.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
struct Memory final : BlobPort {
    std::vector<std::uint8_t> durable,staged;
    unsigned reads=0,writes=0,commits=0;
    BlobResult readResult=BlobResult::Ok,writeResult=BlobResult::Ok,commitResult=BlobResult::Ok;
    bool badReadback=false,applyBeforeCommitError=false,failReadback=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        ++reads;size=durable.size();if(readResult!=BlobResult::Ok)return readResult;
        if(failReadback && commits)return BlobResult::Io;
        if(!size)return BlobResult::Missing;
        if(size>capacity)return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);
        if(badReadback && commits)out[size-1]^=1;
        return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* bytes,std::size_t size) override {
        ++writes;if(writeResult!=BlobResult::Ok)return writeResult;
        staged.assign(bytes,bytes+size);return BlobResult::Ok;
    }
    BlobResult commit() override {
        ++commits;if(applyBeforeCommitError)durable=staged;
        if(commitResult!=BlobResult::Ok)return commitResult;
        durable=staged;return BlobResult::Ok;
    }
};
static void fresh_defaults_missing_and_exact_record() {
    Memory memory;DeviceSettingsStore store(memory);DeviceSettings value{1,2,2,0};
    CHECK(store.load(value)==BlobResult::Missing && value.valid());
    CHECK(value.hudBrightness==10 && value.tftBrightness==10 && value.quality==1 && value.fpsCap==4);
    CHECK(!memory.writes && !memory.commits);
    value={1,10,2,0};CHECK(store.save(value)==BlobResult::Ok);
    CHECK(memory.durable==std::vector<std::uint8_t>({'C','S','D','2',2,0,0,0,1,10,2,0,5,0,10,0}));
    CHECK(store.load(value)==BlobResult::Ok && value.hudBrightness==1 && value.tftBrightness==10 && value.quality==2 && !value.fpsCap);
    CHECK(store.save(value)==BlobResult::Ok && memory.writes==1 && memory.commits==1);
}
static void source_boundaries_roundtrip() {
    Memory memory;DeviceSettingsStore store(memory);
    for(unsigned hud:{1u,10u})for(unsigned tft:{1u,10u})for(unsigned q:{0u,2u})for(unsigned fps:{0u,4u}) {
        DeviceSettings value{std::uint8_t(hud),std::uint8_t(tft),std::uint8_t(q),std::uint8_t(fps)};
        CHECK(value.valid() && store.save(value)==BlobResult::Ok);DeviceSettings loaded;
        CHECK(store.load(loaded)==BlobResult::Ok && loaded.hudBrightness==hud && loaded.tftBrightness==tft && loaded.quality==q && loaded.fpsCap==fps);
    }
}
static void invalid_input_never_touches_storage() {
    const DeviceSettings invalid[]{ {0,10,1,4},{11,10,1,4},{10,0,1,4},{10,11,1,4},{10,10,3,4},{10,10,1,5},{255,255,255,255} };
    for(const auto& value:invalid) {
        Memory memory;DeviceSettingsStore store(memory);
        CHECK(!value.valid() && store.save(value)==BlobResult::InvalidInput);
        CHECK(!memory.reads && !memory.writes && !memory.commits);
    }
}
static void malformed_or_unknown_existing_data_cannot_be_overwritten() {
    Memory valid;DeviceSettingsStore store(valid);CHECK(store.save({})==BlobResult::Ok);
    auto reject=[](std::vector<std::uint8_t> record,BlobResult expected) {
        Memory memory;memory.durable=record;DeviceSettingsStore store(memory);DeviceSettings out{1,1,0,0};
        CHECK(store.load(out)==expected && out.hudBrightness==10 && out.tftBrightness==10 && out.quality==1 && out.fpsCap==4);
        CHECK(store.save({})==expected && memory.durable==record && !memory.writes && !memory.commits);
    };
    for(unsigned offset:{0u,1u,2u,3u,5u,6u,7u}) {auto record=valid.durable;record[offset]^=1;reject(record,BlobResult::Corrupt);}
    for(unsigned version:{0u,3u,255u}) {auto record=valid.durable;record[4]=version;reject(record,BlobResult::Incompatible);}
    for(unsigned offset=8;offset<12;++offset) {auto record=valid.durable;record[offset]=255;reject(record,BlobResult::Corrupt);}
    auto record=valid.durable;record.pop_back();reject(record,BlobResult::Corrupt);
    record=valid.durable;record.push_back(0);reject(record,BlobResult::Corrupt);
    reject({1,10,10,1,4},BlobResult::Corrupt); // Legacy source struct is never imported.
}
static void read_write_commit_and_verify_errors_remain_distinct() {
    for(const auto result:{BlobResult::Io,BlobResult::Incompatible,BlobResult::Corrupt}) {
        Memory memory;memory.readResult=result;DeviceSettingsStore store(memory);DeviceSettings out;
        CHECK(store.load(out)==result && store.save({})==result && !memory.writes);
    }
    {Memory memory;memory.writeResult=BlobResult::WriteFailed;DeviceSettingsStore store(memory);
        CHECK(store.save({})==BlobResult::WriteFailed && !memory.commits && memory.durable.empty());}
    {Memory memory;memory.commitResult=BlobResult::CommitFailed;DeviceSettingsStore store(memory);
        CHECK(store.save({})==BlobResult::CommitFailed && memory.durable.empty());DeviceSettings out;
        CHECK(store.load(out)==BlobResult::Missing);}
    {Memory memory;memory.badReadback=true;DeviceSettingsStore store(memory);
        CHECK(store.save({})==BlobResult::VerifyFailed);}
    {Memory memory;memory.failReadback=true;DeviceSettingsStore store(memory);
        CHECK(store.save({})==BlobResult::VerifyFailed);}
    {Memory memory;memory.applyBeforeCommitError=true;memory.commitResult=BlobResult::CommitFailed;DeviceSettingsStore store(memory);
        CHECK(store.save({3,7,2,2})==BlobResult::CommitFailed);DeviceSettings out;
        CHECK(store.load(out)==BlobResult::Ok && out.hudBrightness==3 && out.tftBrightness==7 && out.quality==2 && out.fpsCap==2);}
    {Memory memory;DeviceSettingsStore store(memory);CHECK(store.save({1,2,0,0})==BlobResult::Ok);
        const auto old=memory.durable;memory.commitResult=BlobResult::CommitFailed;
        CHECK(store.save({10,10,2,4})==BlobResult::CommitFailed && memory.durable==old);
        DeviceSettingsStore reboot(memory);DeviceSettings out;CHECK(reboot.load(out)==BlobResult::Ok && out.hudBrightness==1 && out.tftBrightness==2 && !out.quality && !out.fpsCap);}
}
static void audio_record_and_legacy_upgrade() {
    Memory memory;
    memory.durable={'C','S','D','2',2,0,0,0,3,7,0,2,8,6,5,0};
    DeviceSettingsStore store(memory);DeviceSettings value;
    CHECK(store.load(value)==BlobResult::Ok);
    CHECK(value.volume==8 && value.micDb==6 && value.outputDb==5);
    const auto saved=memory.durable;
    CHECK(store.save(value)==BlobResult::Ok && memory.durable==saved && !memory.writes);
    memory.durable={'C','S','D','2',1,0,0,0,2,8,2,3};
    CHECK(store.load(value)==BlobResult::Ok && !memory.writes);
    CHECK(value.volume==5 && value.micDb==0 && value.outputDb==10);
    CHECK(value.hudBrightness==2 && value.tftBrightness==8 && value.quality==2 && value.fpsCap==3);
    value.volume=9;value.micDb=4;value.outputDb=5;
    CHECK(store.save(value)==BlobResult::Ok && memory.writes==1 && memory.commits==1);
    DeviceSettingsStore reboot(memory);DeviceSettings loaded;
    CHECK(reboot.load(loaded)==BlobResult::Ok && loaded.volume==9 && loaded.micDb==4 && loaded.outputDb==5);
    const auto upgraded=memory.durable;
    CHECK(store.save(loaded)==BlobResult::Ok && memory.writes==1);
    for(unsigned offset:{12u,13u,14u,15u}) {
        memory.durable=upgraded;memory.durable[offset]=255;
        CHECK(store.load(loaded)==BlobResult::Corrupt);
        CHECK(store.save(value)==BlobResult::Corrupt && memory.writes==1);
    }
    memory.durable=upgraded;memory.failReadback=false;memory.commitResult=BlobResult::CommitFailed;
    value.micDb=7;
    CHECK(store.save(value)==BlobResult::CommitFailed && memory.durable==upgraded);
    CHECK(reboot.load(loaded)==BlobResult::Ok && loaded.micDb==4);
}
int main() {
    audio_record_and_legacy_upgrade();
    fresh_defaults_missing_and_exact_record();source_boundaries_roundtrip();invalid_input_never_touches_storage();
    malformed_or_unknown_existing_data_cannot_be_overwritten();read_write_commit_and_verify_errors_remain_distinct();
    std::puts("PASS source device preferences: defaults/bounds/canonical record/no overwrite/unchanged writes/storage failures/reboot");
}
