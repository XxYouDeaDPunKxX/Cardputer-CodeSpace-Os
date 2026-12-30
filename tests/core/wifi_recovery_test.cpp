#include "csos/local_application.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> durable{1},pending;unsigned writes=0;
    BlobResult readResult=BlobResult::Ok,commitResult=BlobResult::Ok;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size();if(readResult!=BlobResult::Ok)return readResult;
        if(!size)return BlobResult::Missing;
        if(size>capacity)return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out);return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {++writes;pending.assign(data,data+size);return BlobResult::Ok;}
    BlobResult commit() override {if(commitResult!=BlobResult::Ok)return commitResult;durable=pending;return BlobResult::Ok;}
};
struct Station : StationPort {
    StationObservation observation;unsigned stops=0,starts=0;WifiProfile target;
    bool stop(std::uint32_t attempt) override {++stops;observation={};observation.attempt=attempt;return true;}
    bool start(const WifiProfile& profile,std::uint32_t attempt) override {++starts;target=profile;observation={};observation.attempt=attempt;observation.phase=StationPhase::Starting;return true;}
};
struct Scan : WifiScanPort {
    bool start(std::uint32_t,std::uint32_t,const WifiScanKnown&) override{return false;}
    void cancel(std::uint32_t) override{}
    WifiScanSnapshot observe(std::uint32_t) override{return {};}
};
static WifiProfile profile(const char* ssid){WifiProfile p;std::strcpy(p.ssid,ssid);std::strcpy(p.password,"sample-pass");return p;}
struct Path {
    Memory memory,accessMemory;WifiSettingsStore store{memory};AccessSettingsStore accessStore{accessMemory};
    WifiProfiles saved;AccessSettings access;AccessSetup accessSetup{accessStore,access};Station station;Scan scan;
    HomeState home;SessionState session;NetworkRuntime network{station,scan,store,saved,home,session};
    WifiSetup wifi{store,saved};SessionNetworkSetup pending{network};
    LocalApplication app{home,network,wifi,accessSetup,pending,""};std::uint32_t now=100;LocalKeys keys;
    Path(){const auto read=store.load(saved);CHECK(read==BlobResult::Corrupt);wifi.observeArchive(read);network.pause(true);}
    void press(Key key,const LocalFrame& shown){app.accept(keys.accept({0,key,KeyEdge::Down}),shown,now++);app.accept(keys.accept({0,key,KeyEdge::Up}),shown,now++);}
    void press(Key key){press(key,app.frame(now));}
    void type(const char* text){for(;*text;++text){LocalKey key;key.event={0,Key::A,KeyEdge::Down};key.text=*text;const auto shown=app.frame(now);app.accept(key,shown,now++);}}
    void tick(){network.tick(station.observation,now++);app.tick(now++);}
    void online(const char* name){station.observation.phase=StationPhase::Online;station.observation.link=1;std::strcpy(station.observation.ssid,name);tick();}
    SessionToken active(){CHECK(network.choose(profile("original"),now++));tick();online("original");CHECK(home.online() && !memory.writes);
        const auto token=session.begin();CHECK(session.transportConnected(token) && session.authenticated(token) && session.negotiated(token) && session.imagePresented(token) && app.sessionAcquired(token));return token;}
    LocalFrame warning(bool inSession=false,bool menu=false){
        if(inSession){app.gesture(ControlGesture::Open);for(unsigned n=0;n<3;++n)press(Key::Tab);press(Key::Enter);press(Key::Enter);press(Key::Enter);}
        else if(menu){app.gesture(ControlGesture::Cycle);press(Key::Enter);press(Key::Enter);}
        else press(Key::Enter);
        CHECK(wifi.page()==WifiSetupPage::Scanning);const WifiScanEntry entry[]{ {"next",-40,false} };
        CHECK(wifi.scanned(wifi.scanRequest(),entry,1,1,true));press(Key::Enter);CHECK(wifi.page()==WifiSetupPage::Password);
        type("sample-pass");const auto previous=app.frame(now);press(Key::Enter);
        CHECK(wifi.page()==WifiSetupPage::ConfirmRecovery && !memory.writes && wifi.savePolicy()==SettingsSavePolicy::PreserveInvalid);
        const auto out=app.frame(now);press(Key::Enter,previous);CHECK(wifi.page()==WifiSetupPage::ConfirmRecovery);return out;
    }
};
static void offline_confirmed_candidate_is_tested_before_replacing_only_its_archive(){
    Path p;p.warning();CHECK(!p.station.stops);p.press(Key::Enter);CHECK(p.station.stops==1 && !p.memory.writes);
    p.tick();CHECK(p.station.starts==1 && !p.memory.writes);p.online("wrong");CHECK(!p.memory.writes && !p.home.online());
    p.online("next");CHECK(p.home.online() && p.memory.writes==1 && p.network.change().saveState()==NetworkSaveState::Saved && p.saved.find("next")==0);
    CHECK(p.accessMemory.durable==std::vector<std::uint8_t>{1} && !p.accessMemory.writes);
}
static void active_linux_and_closed_state_still_wait_for_true_session_release(){
    Path p;const auto token=p.active();const auto stops=p.station.stops;p.warning(true);p.press(Key::Enter);
    CHECK(p.session.phase()==SessionPhase::Active && p.station.stops==stops && !p.memory.writes);
    CHECK(std::get<WifiSetupView>(p.app.frame(p.now)).confirmCandidate);p.press(Key::Enter);
    CHECK(p.pending.deferred());p.tick();CHECK(p.station.stops==stops);
    CHECK(p.session.requestClose(token));p.tick();CHECK(p.station.stops==stops);
    CHECK(p.session.closed(token));p.tick();CHECK(p.station.stops==stops);
    CHECK(p.app.sessionReleased(token));p.tick();CHECK(p.station.stops==stops+1 && !p.memory.writes);
    p.tick();p.online("next");CHECK(p.memory.writes==1 && p.saved.find("next")>=0);
}
static void cancellation_and_failed_or_racing_storage_do_not_get_recovery_authority(){
    Path cancelled;cancelled.warning();cancelled.press(Key::Option);CHECK(cancelled.wifi.page()==WifiSetupPage::Networks && !cancelled.station.stops && !cancelled.memory.writes);
    cancelled.wifi.close();CHECK(cancelled.wifi.savePolicy()==SettingsSavePolicy::PreserveInvalid);
    for(unsigned failure=0;failure<5;++failure){
        Path p;p.warning();p.press(Key::Enter);p.tick();
        if(failure==0){p.network.cancelChange();p.online("next");CHECK(!p.memory.writes);continue;}
        if(failure==1)p.memory.readResult=BlobResult::Io;
        if(failure==2)p.memory.readResult=BlobResult::Incompatible;
        if(failure==3)p.memory.commitResult=BlobResult::CommitFailed;
        if(failure==4){Memory seed;seed.durable.clear();WifiSettingsStore store(seed);WifiProfiles other;CHECK(other.remember(profile("different-valid")) && store.save(other)==BlobResult::Ok);p.memory.durable=seed.durable;}
        p.online("next");CHECK(p.home.online() && p.network.change().saveState()==NetworkSaveState::Failed && p.saved.count==0 && p.memory.writes==(failure==3?1u:0u));
    }
    Path ordinary;CHECK(ordinary.network.choose(profile("ordinary"),ordinary.now++));ordinary.tick();ordinary.online("ordinary");
    CHECK(ordinary.home.online() && !ordinary.memory.writes && ordinary.network.change().saveResult()==BlobResult::Corrupt);
}
static void cancelling_later_edit_preserves_the_confirmed_candidates_policy(){
    for(bool replace:{false,true}){
        Path p;const auto token=p.active();const auto first=p.pending.prepare(profile("first"),true,token,replace?SettingsSavePolicy::ReplaceDamaged:SettingsSavePolicy::PreserveInvalid);
        CHECK(p.pending.confirm(first,token));const auto second=p.pending.prepare(profile("second"),true,token,replace?SettingsSavePolicy::PreserveInvalid:SettingsSavePolicy::ReplaceDamaged);
        p.pending.cancelEdit(second);CHECK(p.session.requestClose(token) && p.session.closed(token));p.pending.sessionReleased(token);
        p.pending.tick(p.now++);p.tick();p.online("first");CHECK(p.memory.writes==(replace?1u:0u));
    }
}
static void completed_save_status_is_observed_once_per_transaction(){
    for(bool failed:{true,false}) {
        Path p;p.memory.durable.clear();WifiProfiles fresh;p.wifi.observeArchive(p.store.load(fresh));
        if(failed)p.memory.durable={1}; // Damage after the fresh boot classification.
        CHECK(p.network.choose(profile("original"),p.now++));p.tick();p.online("original");
        CHECK(p.network.change().saveState()==(failed?NetworkSaveState::Failed:NetworkSaveState::Saved));
        if(!failed) {
            p.memory.durable={1};WifiProfiles probe;p.wifi.observeArchive(p.store.load(probe)); // A newer real read must outlive the old successful save.
        }
        p.memory.writes=0;p.app.tick(p.now++);p.warning(false,true);
        CHECK(p.wifi.page()==WifiSetupPage::ConfirmRecovery && !p.memory.writes);
    }
}
int main(){offline_confirmed_candidate_is_tested_before_replacing_only_its_archive();active_linux_and_closed_state_still_wait_for_true_session_release();
    cancellation_and_failed_or_racing_storage_do_not_get_recovery_authority();cancelling_later_edit_preserves_the_confirmed_candidates_policy();completed_save_status_is_observed_once_per_transaction();
    std::puts("PASS real Wi-Fi/application/pending/runtime/store recovery: shown consent, candidate policy, verified Online, true session release and protected faults");}
