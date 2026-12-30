#include "csos/local_application.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static unsigned guideWidth(const char* text,bool) {return unsigned(std::strlen(text)*8);}
struct Memory : BlobPort {
    std::vector<std::uint8_t> bytes,pending; unsigned writes=0; bool fail=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=bytes.size(); if(!size) return BlobResult::Missing; CHECK(size<=capacity);
        std::copy(bytes.begin(),bytes.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override { ++writes; pending.assign(in,in+size); return BlobResult::Ok; }
    BlobResult commit() override { if(fail) return BlobResult::CommitFailed; bytes=pending; return BlobResult::Ok; }
};
struct Station : StationPort {
    StationObservation observation{}; unsigned stops=0,starts=0; WifiProfile target{};
    bool stop(std::uint32_t attempt) override { ++stops; observation={}; observation.attempt=attempt; return true; }
    bool start(const WifiProfile& p,std::uint32_t attempt) override {
        ++starts; target=p; observation={}; observation.attempt=attempt; observation.phase=StationPhase::Starting; return true;
    }
};
struct Scan : WifiScanPort {
    bool start(std::uint32_t,std::uint32_t,const WifiScanKnown&) override { return false; }
    void cancel(std::uint32_t) override {}
    WifiScanSnapshot observe(std::uint32_t) override { return {}; }
};
struct Path {
    Memory wifiMemory,accessMemory; WifiSettingsStore wifiStore{wifiMemory}; AccessSettingsStore accessStore{accessMemory};
    WifiProfiles profiles; AccessSettings settings; HomeState home; SessionState session; Station station; Scan scan;
    NetworkRuntime network{station,scan,wifiStore,profiles,home,session}; WifiSetup wifi{wifiStore,profiles};
    AccessSetup access{accessStore,settings}; SessionNetworkSetup pending{network};
    LocalApplication app{home,network,wifi,access,pending,"sample-8089.app.github.dev",guideWidth}; LocalKeys keys;
    std::uint32_t now=100;
    LocalDispatch press(Key key) {
        const auto shown=app.frame(now); auto result=app.accept(keys.accept({0,key,KeyEdge::Down}),shown,now++);
        app.accept(keys.accept({0,key,KeyEdge::Up}),shown,now++); return result;
    }
    void type(const char* text) { while(*text) { LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*text++; const auto shown=app.frame(now); app.accept(key,shown,now++); } }
    void tick() { network.tick(station.observation,now++); app.tick(now++); }
    void connected() {
        network.pause(true); WifiProfile p{}; std::strcpy(p.ssid,"saved-network"); std::strcpy(p.password,"sample-pass");
        CHECK(network.choose(p,now++)); tick(); station.observation.phase=StationPhase::Online;
        std::strcpy(station.observation.ssid,p.ssid); station.observation.link=1; tick(); CHECK(home.online());
    }
    SessionToken active() {
        const auto token=session.begin(); CHECK(session.transportConnected(token) && session.authenticated(token));
        CHECK(session.negotiated(token) && session.imagePresented(token) && app.sessionAcquired(token)); return token;
    }
    void accessMenu(unsigned selected) {
        app.gesture(inSession()?ControlGesture::Open:ControlGesture::Cycle);
        if(inSession()) { for(unsigned i=0;i<3;++i) press(Key::Tab); press(Key::Enter); }
        press(Key::Enter); for(unsigned i=0;i<selected;++i) press(Key::Tab); press(Key::Enter);
    }
    bool inSession() { return app.inSession(); }
    void candidate() {
        accessMenu(0); CHECK(wifi.page()==WifiSetupPage::Scanning);
        const WifiScanEntry entries[]={{"next-network",-40,true}};
        CHECK(wifi.scanned(wifi.scanRequest(),entries,1,1,true)); press(Key::Enter);
    }
};
static void home_keeps_start_and_connect_separate_without_implicit_requests() {
    Path p; CHECK(p.app.local() && std::holds_alternative<HomeView>(p.app.frame(p.now)));
    CHECK(p.station.starts==0 && p.wifiMemory.writes==0);
    p.home.network(true); CHECK(p.home.observeHost(HostPhase::Stopped,p.now,p.home.context()));
    auto start=p.press(Key::Enter); CHECK(start.consumed && std::get<HomeIntent>(start.request).action==HomeAction::StartCodespace);
    CHECK(p.home.observeHost(HostPhase::Running,p.now,p.home.context()));
    CHECK(p.home.observeDesktop(DesktopPhase::Ready,p.now,p.home.context()));
    auto connect=p.press(Key::Enter); CHECK(std::get<HomeIntent>(connect.request).action==HomeAction::ConnectDesktop);
    CHECK(p.session.phase()==SessionPhase::Idle && p.station.starts==0);
}
static void opt_gesture_and_focus_preserve_screen_roles_and_exclusive_input() {
    Path p; p.app.gesture(ControlGesture::Cycle); CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Tools);
    p.app.gesture(ControlGesture::Close); const auto token=p.active();
    CHECK(!p.app.local() && std::holds_alternative<std::monostate>(p.app.frame(p.now)));
    p.app.gesture(ControlGesture::Cycle); CHECK(!p.app.local());
    p.app.gesture(ControlGesture::Open); CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.context.inSession);
    auto mic=p.press(Key::Enter); CHECK(mic.consumed && std::get<LocalCommand>(mic.request).action==LocalAction::SetCapture);
    p.app.gesture(ControlGesture::Close); CHECK(!p.app.local() && p.session.phase()==SessionPhase::Active);
    CHECK(!p.app.sessionReleased({token.context,token.attempt+1}) && p.app.inSession());
}
static void access_confirmation_invalidates_probes_once_and_returns_without_key_replay() {
    Path p; p.connected(); p.active(); const auto context=p.home.context(); p.accessMenu(3);
    auto edit=p.app.frame(p.now); CHECK(std::get<AccessView>(edit).inSession);
    p.type("sample-code"); p.press(Key::Enter); CHECK(p.access.view().identity.page==AccessPage::Confirm);
    LocalKey enter{}; enter.event={0,Key::Enter,KeyEdge::Down}; p.app.accept(enter,edit,p.now++);
    CHECK(p.accessMemory.writes==0); p.press(Key::Enter);
    CHECK(p.access.outcome()==AccessOutcome::Saved && p.home.context()!=context && p.home.online());
    CHECK(p.session.phase()==SessionPhase::Active); const auto saved=p.home.context(); p.app.tick(p.now++);
    CHECK(p.home.context()==saved); auto dismiss=p.press(Key::Enter);
    CHECK(dismiss.consumed && std::holds_alternative<std::monostate>(dismiss.request) && !p.app.local());
}
static void cancel_and_busy_management_preserve_existing_configuration() {
    Path p; p.connected(); p.accessMenu(3); const auto context=p.home.context(); p.type("discard");
    CHECK(p.press(Key::Option).consumed && std::holds_alternative<HomeView>(p.app.frame(p.now)));
    CHECK(p.home.context()==context && !p.settings.desktopPin[0] && p.accessMemory.writes==0);
    CHECK(p.home.observeHost(HostPhase::Stopped,p.now,p.home.context()) && p.home.requestStart(p.now));
    p.app.gesture(ControlGesture::Cycle); p.press(Key::Enter); p.press(Key::Tab);
    const auto menu=p.app.frame(p.now);
    p.app.accept(p.keys.accept({0,Key::Enter,KeyEdge::Down}),menu,p.now++);
    CHECK(std::get<MenuView>(p.app.frame(p.now)).notice[0]);
    p.app.accept(p.keys.accept({0,Key::Enter,KeyEdge::Up}),menu,p.now++);
    CHECK(std::holds_alternative<MenuView>(p.app.frame(p.now)));
    CHECK(std::get<MenuView>(p.app.frame(p.now)).notice[0] && p.access.view().identity.page==AccessPage::Closed);
}
static void detected_network_uses_password_editor_then_existing_transaction() {
    Path p; p.press(Key::Enter); CHECK(p.wifi.page()==WifiSetupPage::Scanning);
    const WifiScanEntry entries[]={{"observed-network",-40,false}};
    CHECK(p.wifi.scanned(p.wifi.scanRequest(),entries,1,1,true)); p.press(Key::Enter);
    CHECK(p.wifi.page()==WifiSetupPage::Password && std::holds_alternative<WifiSetupView>(p.app.frame(p.now)));
    p.type("sample-pass"); p.press(Key::Enter); CHECK(p.wifi.page()==WifiSetupPage::Closed);
    CHECK(p.station.stops==1 && p.station.starts==0); p.tick(); CHECK(p.station.starts==1);
    CHECK(std::strcmp(p.station.target.ssid,"observed-network")==0);
}
static void session_network_confirmation_waits_for_display_and_real_cleanup() {
    Path p; p.connected(); const auto token=p.active(); const auto before=p.station.stops;
    p.candidate(); const auto confirmation=std::get<WifiSetupView>(p.app.frame(p.now));
    CHECK(confirmation.confirmCandidate && confirmation.candidateRequest && confirmation.inSession);
    auto stale=confirmation; stale.confirmCandidate=false; stale.candidateRequest=0;
    LocalKey enter{}; enter.event={0,Key::Enter,KeyEdge::Down}; p.app.accept(enter,LocalFrame{stale},p.now++);
    CHECK(!p.pending.deferred()); p.press(Key::Enter); CHECK(p.pending.deferred() && !p.app.local());
    p.tick(); CHECK(p.station.stops==before && p.session.phase()==SessionPhase::Active);
    CHECK(p.session.requestClose(token) && p.session.closed(token)); p.tick(); CHECK(p.station.stops==before);
    CHECK(p.app.sessionReleased(token)); p.tick(); CHECK(p.station.stops==before+1);
}
static void cancelling_later_network_edit_keeps_earlier_confirmed_choice() {
    Path p; p.connected(); p.active(); p.candidate(); p.press(Key::Enter); CHECK(p.pending.deferred());
    p.candidate(); CHECK(p.pending.confirmationPending()); p.press(Key::Option);
    CHECK(!p.pending.confirmationPending() && p.pending.deferred() && !p.app.local());
}
static void forgetting_current_profile_notifies_runtime_only_after_durable_success() {
    for(bool failed:{true,false}) {
        Path p; p.connected(); p.active(); p.accessMenu(0); CHECK(p.wifi.scanned(p.wifi.scanRequest(),nullptr,0,0,true));
        p.press(Key::Tab); p.press(Key::Tab); p.press(Key::Enter); p.press(Key::Enter);
        CHECK(p.wifi.page()==WifiSetupPage::ConfirmForget); p.wifiMemory.fail=failed; const auto before=p.station.stops;
        p.press(Key::Enter); CHECK(p.home.online() && p.station.stops==before);
        if(failed) CHECK(p.profiles.find("saved-network")>=0 && p.network.activeProfile().ssid[0]);
        else CHECK(p.profiles.find("saved-network")==-1 && !p.network.activeProfile().ssid[0]);
    }
}
static void old_forget_confirmation_cannot_delete_a_different_saved_network() {
    Path p; p.connected(); WifiProfile other{}; std::strcpy(other.ssid,"other-network"); CHECK(p.profiles.remember(other));
    CHECK(p.wifiStore.save(p.profiles)==BlobResult::Ok); p.active(); p.accessMenu(0);
    CHECK(p.wifi.scanned(p.wifi.scanRequest(),nullptr,0,0,true));
    for(unsigned i=0;i<3;++i) p.press(Key::Tab);
    p.press(Key::Enter); p.press(Key::Enter); const auto old=p.app.frame(p.now);
    CHECK(std::get<WifiSetupView>(old).page==WifiSetupPage::ConfirmForget);
    p.press(Key::Grave); p.press(Key::Tab); p.press(Key::Enter);
    const auto writes=p.wifiMemory.writes; LocalKey enter{}; enter.event={0,Key::Enter,KeyEdge::Down};
    p.app.accept(enter,old,p.now++);
    CHECK(p.wifiMemory.writes==writes && p.profiles.find("saved-network")>=0 && p.profiles.find("other-network")>=0);
}
static void cancelling_the_picker_restores_background_recovery() {
    Path p; CHECK(p.network.phase()==NetworkRuntimePhase::Offline);
    p.press(Key::Enter); CHECK(p.network.phase()==NetworkRuntimePhase::Paused);
    p.press(Key::Option); p.tick(); CHECK(p.network.phase()==NetworkRuntimePhase::Offline);
    CHECK(p.wifiMemory.writes==0 && std::holds_alternative<HomeView>(p.app.frame(p.now)));
}
static void manual_network_transaction_keeps_tft_busy_and_only_allows_cancellation() {
    for(bool touch:{false,true}) {
    Path p; p.press(Key::Enter); const WifiScanEntry entry[]={{"picked-network",-40,true}};
    CHECK(p.wifi.scanned(p.wifi.scanRequest(),entry,1,1,true)); p.press(Key::Enter);
    const auto busy=std::get<HomeView>(p.app.frame(p.now));
    CHECK(busy.phase==HomePhase::ChangingNetwork && busy.primary==HomeAction::CancelNetworkChange && !busy.manageEnabled);
    CHECK(busy.networkAttempt==p.network.change().attempt());
    CHECK(!p.app.cancelNetworkChange(busy.networkAttempt+1,busy.context));
    CHECK(!p.app.cancelNetworkChange(busy.networkAttempt,busy.context+1));
    p.app.gesture(ControlGesture::Open); p.press(Key::Tab); p.press(Key::Enter);
    CHECK(p.wifi.page()==WifiSetupPage::Closed && std::holds_alternative<HomeView>(p.app.frame(p.now)));
    if(touch) {
        auto stale=busy;++stale.networkAttempt;
        CHECK(!p.app.tap(20,190,stale,p.now++).consumed);
        CHECK(p.app.tap(20,190,busy,p.now++).consumed);
    }else p.press(Key::Option);
    const auto restoring=std::get<HomeView>(p.app.frame(p.now));
    CHECK(restoring.phase==HomePhase::RestoringNetwork && !restoring.primaryEnabled && !restoring.manageEnabled);
    CHECK(!p.app.cancelNetworkChange(busy.networkAttempt,busy.context));
    p.tick(); CHECK(p.network.change().outcome()==NetworkChangeOutcome::Cancelled);
    CHECK(p.station.starts==0 && p.wifiMemory.writes==0);
    }
}
static void delayed_forget_notification_survives_leaving_the_picker() {
    Path p; p.connected(); p.network.pause(false); p.station.observation.phase=StationPhase::Failed; p.tick();
    CHECK(!p.home.online() && p.network.change().phase()!=NetworkChangePhase::Idle);
    p.press(Key::Enter); CHECK(p.wifi.page()==WifiSetupPage::Scanning);
    CHECK(p.wifi.scanned(p.wifi.scanRequest(),nullptr,0,0,true));
    p.press(Key::Tab); p.press(Key::Tab); p.press(Key::Enter); p.press(Key::Enter); p.press(Key::Enter);
    CHECK(p.profiles.find("saved-network")==-1); p.press(Key::Option); p.tick();
    CHECK(p.wifi.page()==WifiSetupPage::Closed && !p.network.activeProfile().ssid[0]);
    const auto starts=p.station.starts; p.tick(); CHECK(p.station.starts==starts && p.profiles.find("saved-network")==-1);
}
static void access_results_remain_readable_until_the_existing_back_key() {
    Path p; p.accessMenu(3); p.type("sample-code"); p.press(Key::Enter); p.press(Key::Enter);
    CHECK(p.access.outcome()==AccessOutcome::Saved && std::holds_alternative<AccessView>(p.app.frame(p.now)));
    p.app.tick(p.now+1000); CHECK(std::holds_alternative<AccessView>(p.app.frame(p.now)));
    p.now+=30000; p.app.tick(p.now); CHECK(std::holds_alternative<AccessView>(p.app.frame(p.now)));
    const auto back=p.press(Key::Enter);
    CHECK(back.consumed && std::holds_alternative<std::monostate>(back.request) && std::holds_alternative<HomeView>(p.app.frame(p.now)));
    p.accessMenu(3); const auto unchanged=p.press(Key::Enter);
    CHECK(unchanged.consumed && std::holds_alternative<std::monostate>(unchanged.request));
    CHECK(p.access.outcome()==AccessOutcome::Unchanged && std::holds_alternative<AccessView>(p.app.frame(p.now)));
    p.now+=30000;p.app.tick(p.now);CHECK(std::holds_alternative<AccessView>(p.app.frame(p.now)));
    p.press(Key::Enter);CHECK(std::holds_alternative<HomeView>(p.app.frame(p.now)));
    CHECK(p.accessMemory.writes==1);
}
static void all_access_outcomes_share_the_same_readable_result_lifetime() {
    for(bool inSession:{false,true})for(auto outcome:{AccessOutcome::Saved,AccessOutcome::SaveFailed,AccessOutcome::Required,
            AccessOutcome::HostMismatch,AccessOutcome::Unchanged,AccessOutcome::Stale}) {
        Path p;if(inSession)p.active();
        if(outcome==AccessOutcome::Unchanged)std::strcpy(p.settings.desktopPin,"existing");
        p.accessMenu(outcome==AccessOutcome::HostMismatch?1:3);
        if(outcome==AccessOutcome::HostMismatch)p.type("wrong-codespace");
        else if(outcome!=AccessOutcome::Required && outcome!=AccessOutcome::Unchanged)p.type("new-code");
        p.press(Key::Enter);
        if(outcome==AccessOutcome::Saved || outcome==AccessOutcome::SaveFailed || outcome==AccessOutcome::Stale) {
            CHECK(p.access.page()==AccessPage::Confirm);
            if(outcome==AccessOutcome::SaveFailed)p.accessMemory.fail=true;
            if(outcome==AccessOutcome::Stale)std::strcpy(p.settings.desktopPin,"external-code");
            p.press(Key::Enter);
        }
        CHECK(p.access.outcome()==outcome && p.access.page()==AccessPage::Result);
        const auto result=std::get<AccessView>(p.app.frame(p.now));
        p.now+=60000;p.app.tick(p.now);
        const auto retained=std::get<AccessView>(p.app.frame(p.now));
        CHECK(retained.identity.revision==result.identity.revision && std::strcmp(retained.title,result.title)==0);
        const auto back=p.press(Key::A);CHECK(back.consumed && std::holds_alternative<std::monostate>(back.request));
        CHECK(p.access.page()==AccessPage::Closed);
        CHECK(inSession?!p.app.local():std::holds_alternative<HomeView>(p.app.frame(p.now)));
    }
}
static void current_control_ownership_does_not_offer_another_lifecycle_request() {
    Path p; p.home.network(true); CHECK(p.home.observeHost(HostPhase::Stopped,p.now,p.home.context()));
    p.app.setControlState(true,false,false); const auto view=std::get<HomeView>(p.app.frame(p.now));
    CHECK(!view.primaryEnabled);
    CHECK(std::holds_alternative<std::monostate>(p.press(Key::Enter).request));
    p.app.setControlState(false,true,false); CHECK(std::get<HomeView>(p.app.frame(p.now)).primaryEnabled);
    CHECK(std::get<HomeIntent>(p.press(Key::Enter).request).action==HomeAction::StartCodespace);
}
static void calibrated_panel_taps_use_visible_current_home_and_list_targets() {
    Path p;auto shown=p.app.frame(p.now);
    CHECK(!p.app.tap(100,160,shown,p.now++).consumed);
    p.app.tap(250,190,shown,p.now++);
    shown=p.app.frame(p.now);CHECK(std::get<MenuView>(shown).identity.page==MenuPage::Tools);
    p.press(Key::Tab);p.app.tap(20,50,shown,p.now++);
    CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Tools);
    shown=p.app.frame(p.now);p.app.tap(20,50,shown,p.now++);
    CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Access);
    shown=p.app.frame(p.now);p.app.tap(20,50,shown,p.now++);
    CHECK(p.wifi.page()==WifiSetupPage::Scanning);
    const WifiScanEntry detected[]={{"first-network",-30,false},{"second-network",-40,false}};
    CHECK(p.wifi.scanned(p.wifi.scanRequest(),detected,2,2,true));
    shown=p.app.frame(p.now);p.app.tap(20,90,shown,p.now++);
    CHECK(p.wifi.page()==WifiSetupPage::Password && std::strcmp(p.wifi.candidate().ssid,"second-network")==0);
    p.app.tap(20,90,shown,p.now++);CHECK(p.wifi.editor().value()[0]==0 && !p.wifiMemory.writes);
    Path stale;stale.home.network(true);stale.home.observeHost(HostPhase::Stopped,stale.now,stale.home.context());
    shown=stale.app.frame(stale.now);stale.home.observeHost(HostPhase::Running,stale.now,stale.home.context());
    stale.home.observeDesktop(DesktopPhase::Ready,stale.now,stale.home.context());
    CHECK(std::holds_alternative<std::monostate>(stale.app.tap(20,190,shown,stale.now++).request));
    shown=stale.app.frame(stale.now);
    const auto connect=stale.app.tap(20,190,shown,stale.now++);
    CHECK(std::get<HomeIntent>(connect.request).action==HomeAction::ConnectDesktop);
    stale.active();stale.app.gesture(ControlGesture::Open);shown=stale.app.frame(stale.now);
    CHECK(!stale.app.tap(20,50,shown,stale.now++).consumed);
    Path availability;availability.app.gesture(ControlGesture::Cycle);
    for(unsigned i=0;i<3;++i)availability.press(Key::Tab);
    availability.press(Key::Enter);availability.app.setControlState(false,false,false);
    shown=availability.app.frame(availability.now);CHECK(!std::get<MenuView>(shown).rows[2].enabled);
    availability.app.setControlState(false,false,true);
    availability.app.tap(20,130,shown,availability.now++);
    CHECK(std::get<MenuView>(availability.app.frame(availability.now)).identity.page==MenuPage::Codespace);
}
static void source_visible_menu_controls_route_existing_navigation_adjustment_and_confirmation() {
    Path p;p.app.gesture(ControlGesture::Cycle);
    auto tap=[&](int x,int y){const auto view=p.app.frame(p.now);return p.app.tap(x,y,view,p.now++);};
    tap(50,220);CHECK(std::get<MenuView>(p.app.frame(p.now)).position==1);
    tap(245,12);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Screens);
    tap(245,12);auto light=p.app.frame(p.now);CHECK(std::get<MenuView>(light).identity.page==MenuPage::Light);
    auto result=tap(45,175);CHECK(std::get<LocalCommand>(result.request).action==LocalAction::TftBrightness);
    CHECK(std::get<LocalCommand>(result.request).adjustment==Adjustment::Increase);
    result=tap(18,175);CHECK(std::get<LocalCommand>(result.request).adjustment==Adjustment::Decrease);
    CHECK(!tap(245,12).consumed); // Light has no Enter action to invent.
    tap(290,12);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Screens);
    p.app.tap(18,175,light,p.now++);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Screens);
    tap(290,12);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Tools);
    tap(15,220);CHECK(std::get<MenuView>(p.app.frame(p.now)).position==0);
    tap(290,12);CHECK(std::holds_alternative<HomeView>(p.app.frame(p.now)));
    p.app.setControlState(false,false,true);p.app.gesture(ControlGesture::Cycle);
    for(unsigned i=0;i<3;++i)tap(50,220);
    tap(250,220);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Codespace);
    tap(50,220);tap(50,220);tap(245,12);
    const auto confirmation=p.app.frame(p.now);CHECK(std::get<MenuView>(confirmation).identity.page==MenuPage::Confirm);
    tap(30,190);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Codespace);
    p.app.tap(200,190,confirmation,p.now++);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Codespace);
    tap(245,12);result=tap(200,190);
    CHECK(std::get<LocalCommand>(result.request).action==LocalAction::StopCodespace && std::get<LocalCommand>(result.request).confirmed);
}
static void source_guide_keeps_phase_focus_back_opt_and_stale_view_identity() {
    for(bool inSession:{false,true}) {
        Path p;if(inSession)p.active();p.app.gesture(inSession?ControlGesture::Open:ControlGesture::Cycle);
        if(inSession){for(unsigned i=0;i<3;++i)p.press(Key::Tab);p.press(Key::Enter);}
        for(unsigned i=0;i<4;++i)p.press(Key::Tab);
        p.press(Key::Enter);p.press(Key::Enter);
        const auto initial=p.app.frame(p.now);const auto guide=std::get<GuideView>(initial);
        CHECK(p.app.local() && guide.revision && guide.inSession==inSession && !guide.topic && !guide.part);
        if(!inSession) {
            p.app.tap(45,225,initial,p.now++);CHECK(std::get<GuideView>(p.app.frame(p.now)).topic==1);
            p.app.tap(45,225,initial,p.now++);CHECK(std::get<GuideView>(p.app.frame(p.now)).topic==1);
            const auto next=p.app.frame(p.now);p.app.tap(280,225,next,p.now++);
            CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Help);p.press(Key::Enter);
        }else CHECK(!p.app.tap(45,225,initial,p.now++).consumed);
        p.press(Key::Enter);CHECK(std::get<GuideView>(p.app.frame(p.now)).part==1);
        LocalKey enter;enter.event={0,Key::Enter,KeyEdge::Down};p.app.accept(enter,initial,p.now++);
        CHECK(std::get<GuideView>(p.app.frame(p.now)).part==1);
        p.press(Key::Period);CHECK(std::get<GuideView>(p.app.frame(p.now)).topic==1);
        p.press(Key::Grave);CHECK(std::get<MenuView>(p.app.frame(p.now)).identity.page==MenuPage::Help);
        p.press(Key::Enter);CHECK(!std::get<GuideView>(p.app.frame(p.now)).topic);
        p.app.gesture(ControlGesture::Close);CHECK(inSession?!p.app.local():std::holds_alternative<HomeView>(p.app.frame(p.now)));
        CHECK(!p.wifiMemory.writes && !p.accessMemory.writes && !p.station.starts);
    }
}
static void source_diagnostic_actions_keep_parent_phase_and_current_retry_without_start() {
    for(bool inSession:{false,true})for(unsigned selected=1;selected<=4;++selected) {
        Path p;SessionToken token;if(inSession)token=p.active();
        DiagnosticFacts initialFacts;initialFacts.home.online=true;initialFacts.home.hostFresh=true;initialFacts.home.host=HostPhase::Stopped;
        if(selected==1 && !inSession)p.app.updateDiagnostics(initialFacts,{});
        p.app.gesture(inSession?ControlGesture::Open:ControlGesture::Cycle);
        if(inSession){for(unsigned n=0;n<3;++n)p.press(Key::Tab);p.press(Key::Enter);}
        for(unsigned n=0;n<4;++n)p.press(Key::Tab);
        p.press(Key::Enter);
        for(unsigned n=0;n<selected;++n)p.press(Key::Tab);
        p.press(Key::Enter);
        const auto initial=p.app.frame(p.now);const auto doc=std::get<DiagnosticDocumentView>(initial);
        CHECK(doc.revision && doc.inSession==inSession && p.app.local());
        CHECK(doc.kind==(selected==1?DiagnosticDocumentKind::Diagnostics:selected==2?DiagnosticDocumentKind::Events:
            selected==3?DiagnosticDocumentKind::Measures:DiagnosticDocumentKind::DeviceInfo));
        CHECK(p.app.liveDiagnostics()==(selected==1 || selected==3));
        if(selected==1 && !inSession) {
            auto changed=initialFacts;changed.home.host=HostPhase::Running;p.app.updateDiagnostics(changed,{});
            CHECK(std::get<DiagnosticDocumentView>(p.app.frame(p.now)).revision!=doc.revision);
            const auto retry=p.app.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},initial,p.now++).request;
            CHECK(std::get<LocalCommand>(retry).action==LocalAction::CheckStatus);
        }
        const auto request=p.press(Key::Enter).request;
        if(selected==1)CHECK(std::get<LocalCommand>(request).action==LocalAction::CheckStatus);
        else CHECK(std::holds_alternative<std::monostate>(request));
        p.press(Key::Period);const auto after=p.app.frame(p.now);
        if(doc.pages>1) {
            LocalKey enter{{0,Key::Enter,KeyEdge::Down}};CHECK(std::holds_alternative<std::monostate>(p.app.accept(enter,initial,p.now++).request));
            CHECK(std::get<DiagnosticDocumentView>(after).page==1);
            if(!inSession){CHECK(!p.app.tap(50,220,initial,p.now++).consumed);CHECK(p.app.tap(20,220,after,p.now++).consumed);}
        }
        p.press(Key::Grave);const auto parent=std::get<MenuView>(p.app.frame(p.now));
        CHECK(parent.identity.page==MenuPage::Help && parent.position==selected);
        p.press(Key::Enter);CHECK(!std::get<DiagnosticDocumentView>(p.app.frame(p.now)).page);
        if(inSession)CHECK(p.app.sessionReleased(token) && std::holds_alternative<HomeView>(p.app.frame(p.now)));
        else {p.app.gesture(ControlGesture::Close);CHECK(std::holds_alternative<HomeView>(p.app.frame(p.now)));}
        CHECK(!p.app.liveDiagnostics() && !p.wifiMemory.writes && !p.accessMemory.writes && !p.station.starts);
    }
}
static void wifi_attempt_progress_and_failure_remain_visible_on_home() {
    Path p;p.network.pause(true);WifiProfile profile{};
    std::strcpy(profile.ssid,"test-network");std::strcpy(profile.password,"wrong-value");
    CHECK(p.network.choose(profile,p.now++));p.tick();
    auto view=std::get<HomeView>(p.app.frame(p.now));
    CHECK(std::strstr(view.notice,"Connecting") && !view.online);
    p.station.observation.phase=StationPhase::Failed;p.tick();p.tick();
    view=std::get<HomeView>(p.app.frame(p.now));
    CHECK(std::strstr(view.notice,"failed") && !view.online && !p.wifiMemory.writes);
    Path saved;saved.connected();view=std::get<HomeView>(saved.app.frame(saved.now));
    CHECK(view.online && std::strstr(view.notice,"saved"));
}
int main() {
    wifi_attempt_progress_and_failure_remain_visible_on_home();
    source_diagnostic_actions_keep_parent_phase_and_current_retry_without_start();
    source_guide_keeps_phase_focus_back_opt_and_stale_view_identity();
    source_visible_menu_controls_route_existing_navigation_adjustment_and_confirmation();
    calibrated_panel_taps_use_visible_current_home_and_list_targets();
    home_keeps_start_and_connect_separate_without_implicit_requests();
    opt_gesture_and_focus_preserve_screen_roles_and_exclusive_input();
    access_confirmation_invalidates_probes_once_and_returns_without_key_replay();
    cancel_and_busy_management_preserve_existing_configuration();
    detected_network_uses_password_editor_then_existing_transaction();
    session_network_confirmation_waits_for_display_and_real_cleanup();
    cancelling_later_network_edit_keeps_earlier_confirmed_choice();
    forgetting_current_profile_notifies_runtime_only_after_durable_success();
    old_forget_confirmation_cannot_delete_a_different_saved_network();
    cancelling_the_picker_restores_background_recovery();
    manual_network_transaction_keeps_tft_busy_and_only_allows_cancellation();
    delayed_forget_notification_survives_leaving_the_picker();
    access_results_remain_readable_until_the_existing_back_key();
    all_access_outcomes_share_the_same_readable_result_lifetime();
    current_control_ownership_does_not_offer_another_lifecycle_request();
    std::puts("Local application: 18 focus/configuration/network/session/panel/guide/document composition scenarios passed.");
}
