#include "csos/access_setup.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable{1},pending;
    unsigned writes=0;
    bool failCommit=false;
    BlobResult readResult=BlobResult::Ok;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size();if(readResult!=BlobResult::Ok)return readResult;
        if(!size)return BlobResult::Missing;
        if(size>capacity)return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {++writes;pending.assign(data,data+size);return BlobResult::Ok;}
    BlobResult commit() override {if(failCommit)return BlobResult::CommitFailed;durable=pending;return BlobResult::Ok;}
};
struct Path {
    Memory memory;AccessSettings live;AccessSettingsStore store{memory};AccessSetup editor{store,live};
    void press(Key key,const AccessIdentity& identity) {LocalKey event;event.event={0,key,KeyEdge::Down};editor.accept(event,identity);}
    void press(Key key){press(key,editor.view().identity);}
    void type(const char* text){for(;*text;++text){LocalKey event;event.event={0,Key::A,KeyEdge::Down};event.text=*text;editor.accept(event,editor.view().identity);}}
    void confirm(){CHECK(editor.open(AccessGroup::Desktop,""));type("new-code");press(Key::Enter);CHECK(editor.view().identity.page==AccessPage::Confirm && !editor.view().recovery);}
};
static void recovery_needs_a_separate_current_warning_and_verified_save(){
    Path p;p.confirm();const auto initial=p.editor.view().identity;p.press(Key::Enter);
    const auto warning=p.editor.view();CHECK(warning.identity.page==AccessPage::Confirm && warning.recovery && warning.identity.revision!=initial.revision);
    CHECK(!p.memory.writes && !p.live.desktopPin[0] && !p.editor.changeGeneration());
    CHECK(std::strcmp(warning.title,"Replace access archive?")==0 && !warning.value[0]);
    CHECK(std::strcmp(warning.recoveryLines[0],"Access data is damaged.")==0);
    CHECK(std::strcmp(warning.recoveryLines[1],"Save new desktop code?")==0);
    CHECK(std::strcmp(warning.recoveryLines[2],"Other archives kept.")==0);
    p.press(Key::Enter,initial);CHECK(!p.memory.writes && p.editor.view().recovery);
    p.press(Key::Enter);CHECK(p.memory.writes==1 && p.editor.outcome()==AccessOutcome::Saved && p.editor.changeGeneration()==1);
    CHECK(std::strcmp(p.live.desktopPin,"new-code")==0 && !p.live.githubToken[0] && !p.live.servicePassword[0]);
    AccessSettings loaded;CHECK(p.store.load(loaded)==BlobResult::Ok && std::strcmp(loaded.desktopPin,"new-code")==0);
}
static void cancellation_and_stale_runtime_preserve_the_damaged_archive(){
    for(unsigned action=0;action<3;++action){
        Path p;p.confirm();p.press(Key::Enter);CHECK(p.editor.view().recovery);
        if(action==0)p.press(Key::Option);
        if(action==1){LocalKey reset;reset.event.edge=KeyEdge::Reset;p.editor.accept(reset,p.editor.view().identity);}
        if(action==2){std::strcpy(p.live.serviceUser,"changed-runtime");p.press(Key::Enter);CHECK(p.editor.outcome()==AccessOutcome::Stale);}
        CHECK(!p.memory.writes && p.memory.durable==std::vector<std::uint8_t>{1} && !p.live.desktopPin[0] && !p.editor.changeGeneration());
        CHECK(!p.editor.view().recovery);
    }
}
static void protected_or_failed_storage_never_publishes_live_recovery(){
    for(unsigned fault=0;fault<4;++fault){
        Path p;p.confirm();p.press(Key::Enter);CHECK(p.editor.view().recovery);
        if(fault==0)p.memory.readResult=BlobResult::Io;
        if(fault==1)p.memory.readResult=BlobResult::Incompatible;
        if(fault==2){
            // A valid record can appear between warning and recovery confirmation.
            Path seed;seed.memory.durable.clear();AccessSettings value;std::strcpy(value.desktopPin,"different-valid");
            CHECK(seed.store.save(value)==BlobResult::Ok);p.memory.durable=seed.memory.durable;
        }
        if(fault==3)p.memory.failCommit=true;
        p.press(Key::Enter);CHECK(p.editor.outcome()==AccessOutcome::SaveFailed && !p.live.desktopPin[0] && !p.editor.changeGeneration());
        CHECK(p.memory.writes==(fault==3?1u:0u));
    }
    for(auto error:{BlobResult::Io,BlobResult::Incompatible}){
        Path p;p.confirm();p.memory.readResult=error;p.press(Key::Enter);
        CHECK(!p.editor.view().recovery && p.editor.outcome()==AccessOutcome::SaveFailed && !p.memory.writes);
    }
}
int main(){
    recovery_needs_a_separate_current_warning_and_verified_save();
    cancellation_and_stale_runtime_preserve_the_damaged_archive();
    protected_or_failed_storage_never_publishes_live_recovery();
    std::puts("PASS real access editor/store recovery: separate current warning, cancellation, no secrets, protected/racing storage and checked live publication");
}
