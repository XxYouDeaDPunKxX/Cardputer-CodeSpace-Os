#include "csos/device_recovery.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable{1},pending;unsigned writes=0,commits=0;
    BlobResult readResult=BlobResult::Ok,writeResult=BlobResult::Ok,commitResult=BlobResult::Ok;
    bool uncertainCommit=false,badReadback=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size();if(readResult!=BlobResult::Ok)return readResult;
        if(!size)return BlobResult::Missing;
        if(size>capacity)return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);if(badReadback && commits)out[size-1]^=1;return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {++writes;if(writeResult!=BlobResult::Ok)return writeResult;pending.assign(data,data+size);return BlobResult::Ok;}
    BlobResult commit() override {++commits;if(uncertainCommit)durable=pending;if(commitResult!=BlobResult::Ok)return commitResult;durable=pending;return BlobResult::Ok;}
};
struct Path {
    Memory memory;DeviceSettings applied{3,7,2,2};DeviceSettingsStore store{memory};DeviceRecovery owner{store,applied};
    void enter(const DeviceRecoveryView& view){owner.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},view);}
    void enter(){enter(owner.view());}
    void warn(){CHECK(owner.save()==BlobResult::Corrupt && owner.active() && !memory.writes);}
};
static void only_the_current_shown_candidate_can_replace_damaged_preferences(){
    {Path audio;audio.warn();auto old=audio.owner.view();++old.candidate.micDb;
        audio.enter(old);CHECK(!audio.memory.writes && audio.owner.active());
        ++audio.applied.outputDb;audio.enter();CHECK(!audio.memory.writes && !audio.owner.active());}
    Path p;p.warn();const auto shown=p.owner.view();CHECK(shown.revision && !shown.inSession && shown.candidate.hudBrightness==3 && shown.candidate.tftBrightness==7 && shown.candidate.quality==2 && shown.candidate.fpsCap==2);
    CHECK(std::strcmp(shown.title,"Device settings damaged")==0);
    CHECK(std::strcmp(shown.lines[0],"Light: HUD 30% TFT 70%")==0 && std::strcmp(shown.lines[1],"Quality Sharp / FPS 20")==0 && std::strcmp(shown.lines[2],"Wi-Fi and access kept.")==0);
    CHECK(p.owner.save()==BlobResult::Corrupt && !p.memory.writes);
    auto old=shown;old.revision=0;p.enter(old);CHECK(!p.memory.writes && p.owner.active());
    p.enter();CHECK(!p.owner.active() && p.owner.result()==BlobResult::Ok && p.memory.writes==1 && p.memory.commits==1);
    DeviceSettings loaded;CHECK(p.store.load(loaded)==BlobResult::Ok && loaded.hudBrightness==3 && loaded.tftBrightness==7 && loaded.quality==2 && loaded.fpsCap==2);
}
static void normal_saves_and_cancel_do_not_add_authority_or_change_applied_values(){
    Path fresh;fresh.memory.durable.clear();CHECK(fresh.owner.save()==BlobResult::Ok && !fresh.owner.active() && fresh.memory.writes==1);
    for(unsigned action=0;action<4;++action){
        Path p;p.warn();const auto old=p.owner.view();LocalKey key;
        key.event={0,action==0?Key::Option:action==1?Key::Grave:Key::None,action==2?KeyEdge::Reset:KeyEdge::Down};
        if(action==3)p.owner.cancel();else p.owner.accept(key,old);
        CHECK(!p.owner.active() && !p.memory.writes && p.applied.hudBrightness==3 && p.applied.tftBrightness==7);
        p.warn();p.enter(old);CHECK(p.owner.active() && !p.memory.writes);
    }
    Path invalid;invalid.applied.hudBrightness=0;CHECK(invalid.owner.save()==BlobResult::InvalidInput && !invalid.owner.active() && !invalid.memory.writes);
}
static void changing_applied_or_stored_data_cannot_inherit_the_old_consent(){
    for(unsigned race=0;race<6;++race){
        Path p;p.warn();
        if(race==0)p.applied.tftBrightness=8;
        if(race==1)p.memory.readResult=BlobResult::Io;
        if(race==2)p.memory.readResult=BlobResult::Incompatible;
        if(race==3)p.memory.durable.clear();
        if(race>=4){Memory seed;seed.durable.clear();DeviceSettingsStore store(seed);CHECK(store.save({1,1,0,0})==BlobResult::Ok);p.memory.durable=seed.durable;if(race==5)p.memory.durable[4]=255;}
        p.enter();CHECK(p.owner.result()!=BlobResult::Ok && !p.memory.writes && p.applied.hudBrightness==3);
    }
}
static void checked_failure_requires_a_new_shown_revision_and_exact_retry(){
    for(unsigned fault=0;fault<4;++fault){
        Path p;p.warn();const auto first=p.owner.view();
        if(fault==0)p.memory.writeResult=BlobResult::WriteFailed;
        if(fault==1)p.memory.commitResult=BlobResult::CommitFailed;
        if(fault==2)p.memory.badReadback=true;
        if(fault==3){p.memory.commitResult=BlobResult::CommitFailed;p.memory.uncertainCommit=true;}
        p.enter();CHECK(p.owner.active() && p.owner.result()==(fault==0?BlobResult::WriteFailed:fault==2?BlobResult::VerifyFailed:BlobResult::CommitFailed));
        const auto writes=p.memory.writes;CHECK(p.owner.view().revision!=first.revision);p.enter(first);CHECK(p.memory.writes==writes);
        p.memory.writeResult=p.memory.commitResult=BlobResult::Ok;p.memory.badReadback=false;p.enter();
        CHECK(!p.owner.active() && p.owner.result()==BlobResult::Ok && p.memory.writes==(fault>=2?1u:2u));
        CHECK(p.applied.hudBrightness==3 && p.applied.tftBrightness==7);
    }
}
int main(){only_the_current_shown_candidate_can_replace_damaged_preferences();normal_saves_and_cancel_do_not_add_authority_or_change_applied_values();
    changing_applied_or_stored_data_cannot_inherit_the_old_consent();checked_failure_requires_a_new_shown_revision_and_exact_retry();
    std::puts("PASS real device preference recovery: shown four-value candidate, scoped consent, applied/store races, cancel and verified failure/retry");}
