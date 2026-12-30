#include "csos/wifi_setup.hpp"
#include "csos/network_change.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable, staged;
    unsigned writes=0;
    BlobResult commitResult=BlobResult::Ok;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size(); if(durable.empty()) return BlobResult::Missing;
        if(size>capacity) return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {
        ++writes; staged.assign(data,data+size); return BlobResult::Ok;
    }
    BlobResult commit() override {
        if(commitResult!=BlobResult::Ok) return commitResult;
        durable=staged; return BlobResult::Ok;
    }
};
struct Station : StationPort {
    unsigned stops=0, starts=0;
    WifiProfile target{};
    bool stop(std::uint32_t) override { ++stops; return true; }
    bool start(const WifiProfile& profile,std::uint32_t) override { ++starts; target=profile; return true; }
};
struct Path {
    Memory memory; WifiSettingsStore store{memory}; WifiProfiles saved;
    WifiSetup setup{store,saved}; LocalKeys keys;
    Station radio; HomeState home; NetworkChange change{radio,store,saved,home};
    void press(Key key) {
        setup.accept(keys.accept({0,key,KeyEdge::Down}));
        setup.accept(keys.accept({0,key,KeyEdge::Up}));
    }
    void configure() {
        CHECK(setup.open()); CHECK(setup.scanned(setup.scanRequest(),nullptr,0,0,true));
        for(unsigned i=0;i<setup.count();++i) press(Key::Tab);
        press(Key::Enter); CHECK(setup.page()==WifiSetupPage::Name);
        press(Key::A); press(Key::Digit1); press(Key::Enter);
        CHECK(setup.page()==WifiSetupPage::Password);
        press(Key::Case); press(Key::Digit2); press(Key::A); press(Key::Enter);
        CHECK(setup.page()==WifiSetupPage::CandidateReady);
    }
    void observe(StationPhase phase,const char* name,std::uint32_t now) {
        StationObservation fact{}; fact.attempt=change.attempt(); fact.phase=phase;
        std::strncpy(fact.ssid,name,sizeof fact.ssid-1); change.observe(fact,now);
    }
};
static void typed_selection_reaches_connection_and_checked_storage_only_after_verified_facts() {
    Path p; p.configure();
    CHECK(p.memory.writes==0 && p.radio.starts==0 && !p.home.online());
    CHECK(p.change.begin(p.setup.candidate(),{},1));
    CHECK(p.radio.stops==1 && p.radio.starts==0 && p.memory.writes==0);
    p.observe(StationPhase::Stopped,"",2);
    CHECK(p.radio.starts==1 && !p.home.online() && p.memory.writes==0);
    CHECK(std::strcmp(p.radio.target.ssid,"a1")==0 && std::strcmp(p.radio.target.password,"@A")==0);
    p.observe(StationPhase::Starting,"",3); CHECK(!p.home.online() && p.memory.writes==0);
    p.observe(StationPhase::Online,"wrong",4); CHECK(!p.home.online() && p.memory.writes==0);
    p.observe(StationPhase::Online,"a1",5);
    CHECK(p.home.online() && p.memory.writes==1 && p.change.saveState()==NetworkSaveState::Saved);
    CHECK(p.saved.find("a1")==0 && !p.home.canConnect(5));
    WifiProfiles loaded; CHECK(p.store.load(loaded)==BlobResult::Ok);
    CHECK(std::strcmp(loaded.items[0].password,"@A")==0);
}
static void cancel_during_new_association_restores_old_network_and_old_profiles() {
    Path p; WifiProfile old{}; std::strcpy(old.ssid,"old"); std::strcpy(old.password,"old-pass");
    CHECK(p.saved.remember(old) && p.store.save(p.saved)==BlobResult::Ok); p.memory.writes=0;
    p.configure(); p.home.network(true);
    CHECK(p.change.begin(p.setup.candidate(),old,1)); p.observe(StationPhase::Stopped,"",2);
    p.change.cancel(); p.observe(StationPhase::Online,"a1",3);
    CHECK(p.memory.writes==0 && !p.home.online());
    p.observe(StationPhase::Stopped,"",4);
    CHECK(std::strcmp(p.radio.target.ssid,"old")==0);
    p.observe(StationPhase::Online,"old",5);
    CHECK(p.home.online() && p.change.outcome()==NetworkChangeOutcome::Cancelled);
    CHECK(p.saved.count==1 && p.saved.find("a1")==-1 && p.memory.writes==0);
}
static void failed_save_and_failed_confirmed_forget_preserve_their_distinct_meanings() {
    Path p; p.configure(); p.memory.commitResult=BlobResult::CommitFailed;
    CHECK(p.change.begin(p.setup.candidate(),{},1)); p.observe(StationPhase::Stopped,"",2);
    p.observe(StationPhase::Online,"a1",3);
    CHECK(p.home.online() && p.change.outcome()==NetworkChangeOutcome::Connected);
    CHECK(p.change.saveState()==NetworkSaveState::Failed && p.saved.count==0);
    CHECK(p.setup.open(p.change.activeProfile()));
    const WifiScanEntry entry[]={{"a1",-30,false}};
    CHECK(p.setup.scanned(p.setup.scanRequest(),entry,1,1,true)); p.press(Key::Enter);
    CHECK(std::strcmp(p.setup.editor().value(),"@A")==0); // active session-only credentials survive
    p.press(Key::Option);
    p.memory.commitResult=BlobResult::Ok;
    CHECK(p.saved.remember(p.change.activeProfile()) && p.store.save(p.saved)==BlobResult::Ok);
    p.memory.commitResult=BlobResult::CommitFailed;
    CHECK(p.setup.open(p.change.activeProfile())); CHECK(p.setup.scanned(p.setup.scanRequest(),nullptr,0,0,true));
    p.press(Key::Tab); p.press(Key::Tab); p.press(Key::Enter); // forget entry
    p.press(Key::Enter); CHECK(p.setup.page()==WifiSetupPage::ConfirmForget); p.press(Key::Enter);
    CHECK(p.setup.notice()==WifiSetupNotice::SaveFailed && !p.setup.forgottenActive());
    CHECK(p.saved.find("a1")==0 && p.home.online());
}
int main() {
    typed_selection_reaches_connection_and_checked_storage_only_after_verified_facts();
    cancel_during_new_association_restores_old_network_and_old_profiles();
    failed_save_and_failed_confirmed_forget_preserve_their_distinct_meanings();
    std::puts("Wi-Fi setup path: 3 real setup/change/Home/storage composition scenarios passed.");
}
