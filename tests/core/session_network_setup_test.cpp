#include "csos/session_network_setup.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> data,pending; unsigned writes=0;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=data.size(); if(!size) return BlobResult::Missing; CHECK(size<=capacity);
        std::copy(data.begin(),data.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override { ++writes; pending.assign(in,in+size); return BlobResult::Ok; }
    BlobResult commit() override { data=pending; return BlobResult::Ok; }
};
struct Station : StationPort {
    unsigned stops=0,starts=0; std::uint32_t attempt=0; WifiProfile target{};
    bool stop(std::uint32_t id) override { ++stops; attempt=id; return true; }
    bool start(const WifiProfile& value,std::uint32_t id) override { ++starts; attempt=id; target=value; return true; }
};
struct Scan : WifiScanPort {
    bool start(std::uint32_t,std::uint32_t,const WifiScanKnown&) override { return false; }
    void cancel(std::uint32_t) override {}
    WifiScanSnapshot observe(std::uint32_t) override { return {}; }
};
static WifiProfile profile(const char* name) { WifiProfile out{}; std::strcpy(out.ssid,name); std::strcpy(out.password,"sample-pass"); return out; }
struct Path {
    Memory memory; WifiSettingsStore store{memory}; WifiProfiles saved; Station station; Scan scan;
    HomeState home; SessionState session; NetworkRuntime runtime{station,scan,store,saved,home,session};
    SessionNetworkSetup setup{runtime}; std::uint32_t clock=1;
    void observe(StationPhase phase,const char* name="") {
        StationObservation o{}; o.attempt=station.attempt; o.phase=phase; o.link=1; std::strncpy(o.ssid,name,32);
        runtime.tick(o,clock++);
    }
    SessionToken active() {
        runtime.pause(true); CHECK(runtime.choose(profile("original"),clock++)); observe(StationPhase::Stopped);
        observe(StationPhase::Online,"original"); CHECK(home.online()); memory.writes=0;
        const auto token=session.begin(); CHECK(session.transportConnected(token)); CHECK(session.authenticated(token));
        CHECK(session.negotiated(token)); CHECK(session.imagePresented(token)); return token;
    }
};
static void confirmed_change_leaves_linux_running_until_true_cleanup_then_verifies_and_saves() {
    Path p; const auto token=p.active(); const auto stops=p.station.stops;
    const auto request=p.setup.prepare(profile("next"),true,token);
    CHECK(request && p.setup.confirmationPending() && !p.setup.deferred());
    CHECK(p.setup.confirm(request,token) && p.setup.deferred());
    p.setup.tick(p.clock++); CHECK(p.station.stops==stops && p.memory.writes==0);
    CHECK(p.session.phase()==SessionPhase::Active && p.home.online());
    CHECK(p.session.requestClose(token)); p.setup.tick(p.clock++);
    CHECK(p.station.stops==stops && p.session.phase()==SessionPhase::Closing);
    CHECK(p.session.closed(token)); p.setup.tick(p.clock++); CHECK(p.station.stops==stops);
    p.setup.sessionReleased({token.context,token.attempt+1}); p.setup.tick(p.clock++); CHECK(p.station.stops==stops);
    p.setup.sessionReleased(token); p.setup.tick(p.clock++);
    CHECK(p.station.stops==stops+1 && !p.setup.pendingName()[0] && !p.home.online() && p.memory.writes==0);
    p.observe(StationPhase::Stopped); CHECK(std::strcmp(p.station.target.ssid,"next")==0);
    p.observe(StationPhase::Online,"next"); CHECK(p.home.online() && p.memory.writes==1 && p.saved.find("next")>=0);
}
static void cancelling_a_later_edit_preserves_the_previously_confirmed_pending_network() {
    Path p; const auto token=p.active(); const auto first=p.setup.prepare(profile("first"),true,token);
    CHECK(p.setup.confirm(first,token)); const auto second=p.setup.prepare(profile("second"),true,token);
    p.setup.cancelEdit(second); CHECK(!p.setup.confirmationPending() && p.setup.deferred());
    CHECK(std::strcmp(p.setup.pendingName(),"first")==0 && p.session.phase()==SessionPhase::Active);
    CHECK(!p.setup.confirm(first,token));
    const auto third=p.setup.prepare(profile("third"),true,token);
    CHECK(!p.setup.confirm(third,{token.context+1,token.attempt}));
    CHECK(std::strcmp(p.setup.pendingName(),"first")==0);
    CHECK(p.setup.confirm(third,token) && std::strcmp(p.setup.pendingName(),"third")==0);
}
static void pre_session_candidate_uses_the_same_transaction_without_extra_confirmation() {
    Path p; p.runtime.pause(true);
    CHECK(p.setup.prepare(profile("first"),false,{}));
    CHECK(!p.setup.confirmationPending() && !p.setup.deferred());
    p.setup.tick(p.clock++); CHECK(p.station.stops==1 && p.memory.writes==0);
    p.observe(StationPhase::Stopped); p.observe(StationPhase::Online,"first");
    CHECK(p.home.online() && p.saved.find("first")==0 && p.memory.writes==1);
}
static void session_end_discards_unconfirmed_draft_and_malformed_inputs_do_nothing() {
    Path p; const auto token=p.active();
    CHECK(!p.setup.prepare({},true,token));
    CHECK(!p.setup.prepare(profile("next"),true,{}));
    const auto request=p.setup.prepare(profile("next"),true,token); CHECK(request);
    CHECK(p.session.requestClose(token) && p.session.closed(token));
    p.setup.sessionReleased(token); CHECK(!p.setup.confirmationPending() && !p.setup.confirm(request,token));
    CHECK(!p.setup.pendingName()[0] && p.memory.writes==0);
}
int main() {
    confirmed_change_leaves_linux_running_until_true_cleanup_then_verifies_and_saves();
    cancelling_a_later_edit_preserves_the_previously_confirmed_pending_network();
    pre_session_candidate_uses_the_same_transaction_without_extra_confirmation();
    session_end_discards_unconfirmed_draft_and_malformed_inputs_do_nothing();
    std::puts("Session network setup: 4 deferred-change/cleanup/transaction scenarios passed.");
}
