#include "csos/local_presenter.hpp"
#include "csos/local_application.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Panel : DisplayPort {
    bool held=false, ready=false, reject=false;
    unsigned calls=0, closes=0;
    const std::uint8_t* retained=nullptr;
    std::vector<std::uint8_t> captured,inFlight,framebuffer=std::vector<std::uint8_t>(320*240*2);
    PixelRegion region{};
    bool initialize() override { return true; }
    bool beginImage(PixelRegion) override { CHECK(!held);return true; }
    void endImage() override { CHECK(!held); }
    bool submit(PixelRegion r,const std::uint8_t* data,std::size_t size) override {
        CHECK(!held && r.x==0 && r.width==320 && r.height==6 && size==3840);
        ++calls; if(reject) return false;
        CHECK(r.y>=0 && r.y+r.height<=240);region=r;
        held=true; retained=data; inFlight.assign(data,data+size); return true;
    }
    bool completed() override {
        CHECK(held); CHECK(std::equal(inFlight.begin(),inFlight.end(),retained));
        if(!ready) return false;
        held=false;ready=false;
        std::copy(inFlight.begin(),inFlight.end(),framebuffer.begin()+region.y*640);
        captured=framebuffer;return true;
    }
    bool readTouch(RawTouch& out) override { CHECK(!held); out={}; return true; }
    bool close() override { ++closes; CHECK(!held); return true; }
};
struct Path {
    Panel panel; ExternalDisplay display{panel}; std::array<std::uint8_t,3840> wire{};
    LocalRasterizer rasterizer;
    LocalPresenter presenter{display,rasterizer,wire.data(),wire.size()}; std::uint32_t clock=1;
    Path() { CHECK(display.initialize()==DisplayResult::Ok); }
    void finishFrame() {
        for(unsigned i=0;i<40;++i) { panel.ready=true; CHECK(presenter.tick(clock++)!=DisplayResult::Fault); }
    }
};
template<class View> static std::vector<std::uint8_t> raster(const View& view) {
    LocalRasterizer r; std::vector<std::uint8_t> bytes(320*240*2);
    for(unsigned y=0;y<240;y+=6) CHECK(r.render(view,y,6,bytes.data()+y*640,3840));
    return bytes;
}
static void desktop_handoff_fences_local_dma_and_never_replays_old_local_frames() {
    Path p; HomeState state; const auto home=homeView(state,1,"",HomeFocus::Primary);
    CHECK(p.presenter.queue(home)); CHECK(p.presenter.tick(1)==DisplayResult::Busy);
    WifiSetupView setup; setup.page=WifiSetupPage::Scanning; CHECK(p.presenter.queue(setup));
    const auto retained=p.wire;
    CHECK(p.presenter.suspend()==DisplayResult::Busy);
    CHECK(p.panel.held && p.wire==retained && p.panel.calls==1);
    CHECK(p.presenter.queue(home)==0 && !p.presenter.resume());
    CHECK(p.presenter.tick(2)==DisplayResult::Busy && p.panel.calls==1);
    p.panel.ready=true; CHECK(p.presenter.suspend()==DisplayResult::Ok);
    CHECK(!p.display.pending() && p.presenter.presentedRevision()==0);
    CHECK(!p.presenter.presentedHome() && !p.presenter.presentedSetup());
    CHECK(p.presenter.tick(3)==DisplayResult::Ok && p.panel.calls==1);
    CHECK(p.presenter.resume()); CHECK(p.presenter.tick(4)==DisplayResult::Ok && p.panel.calls==1);
    p.panel.captured.clear(); CHECK(p.presenter.queue(home));
    CHECK(p.presenter.tick(5)==DisplayResult::Busy && p.panel.calls==2);
    p.clock=6; p.finishFrame(); CHECK(p.presenter.presentedHome() && p.panel.captured==raster(home));
}
static void handoff_cleanup_observes_late_dma_even_after_a_local_timeout() {
    Path p; HomeState state; CHECK(p.presenter.queue(homeView(state,1,"",HomeFocus::Primary)));
    CHECK(p.presenter.tick(1)==DisplayResult::Busy); CHECK(p.presenter.tick(2001)==DisplayResult::Fault);
    const auto retained=p.wire;
    CHECK(p.presenter.suspend()==DisplayResult::Busy && p.wire==retained);
    p.panel.ready=true; CHECK(p.presenter.suspend()==DisplayResult::Ok);
    CHECK(!p.panel.held && !p.presenter.resume());
    CHECK(p.presenter.queue(homeView(state,1,"",HomeFocus::Primary))==0);
}
static void whole_frame_completion_and_real_raster_pixels_agree() {
    Path p; HomeState state; auto view=homeView(state,1,"",HomeFocus::Primary);
    const auto revision=p.presenter.queue(view); CHECK(revision!=0 && p.panel.calls==0);
    CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy && p.panel.calls==1);
    CHECK(p.presenter.presentedRevision()==0 && !p.presenter.presentedHome());
    const auto expected=raster(view); view.context=999; // enqueue must copy the view
    for(unsigned i=0;i<39;++i) {
        p.panel.ready=true; CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);
        CHECK(p.presenter.presentedRevision()==0);
    }
    CHECK(p.panel.calls==40 && p.panel.held); p.panel.ready=true;
    CHECK(p.presenter.tick(p.clock++)==DisplayResult::Ok);
    CHECK(p.presenter.presentedRevision()==revision && p.presenter.presentedHome()->context!=999);
    CHECK(p.panel.captured==expected && !p.presenter.presentedSetup());
    p.presenter.tick(p.clock++); CHECK(p.panel.calls==40);
}
static void queued_page_replacement_cannot_modify_active_or_last_complete_frame() {
    Path p; HomeState state; const auto home=homeView(state,1,"",HomeFocus::Primary);
    const auto first=p.presenter.queue(home); p.presenter.tick(p.clock++);
    WifiSetupView setup; setup.page=WifiSetupPage::Scanning; setup.title=WifiText::Networks;
    const auto skipped=p.presenter.queue(setup);
    setup.page=WifiSetupPage::Name; setup.title=WifiText::Name; std::strcpy(setup.value,"typed-name");
    const auto next=p.presenter.queue(setup); CHECK(next!=skipped);
    // Waiting updates do not touch the buffer retained by the first DMA.
    CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy && p.panel.calls==1);
    // Last completion may immediately start the latest waiting frame.
    for(unsigned i=0;i<39;++i) { p.panel.ready=true; p.presenter.tick(p.clock++); }
    p.panel.ready=true;
    // The fake panel needs a new frame origin when the next frame is submitted.
    p.display.pollCompletion(); const auto firstPixels=p.panel.captured; p.panel.captured.clear();
    p.presenter.tick(p.clock++);
    CHECK(p.presenter.presentedRevision()==first && p.presenter.presentedHome());
    CHECK(firstPixels==raster(home));
    for(unsigned i=0;i<39;++i) {
        p.panel.ready=true; p.presenter.tick(p.clock++);
        CHECK(p.presenter.presentedRevision()==first && !p.presenter.presentedSetup());
    }
    p.panel.ready=true; p.presenter.tick(p.clock++);
    CHECK(p.presenter.presentedRevision()==next && !p.presenter.presentedHome());
    CHECK(std::strcmp(p.presenter.presentedSetup()->value,"typed-name")==0);
    CHECK(p.panel.captured==raster(setup));
}
static void timeout_keeps_unknown_dma_storage_and_rejects_new_work() {
    Path p; HomeState state; const auto view=homeView(state,1,"",HomeFocus::Primary);
    CHECK(p.presenter.queue(view)); p.presenter.tick(0xfffffff0u);
    const auto retained=p.wire;
    CHECK(p.presenter.tick(0x100u)==DisplayResult::Busy);
    CHECK(p.presenter.tick(0x800u)==DisplayResult::Fault);
    CHECK(p.presenter.queue(view)==0 && p.presenter.tick(0x801u)==DisplayResult::Fault);
    CHECK(p.panel.held && p.panel.calls==1 && p.panel.closes==0 && p.wire==retained);
    CHECK(p.presenter.presentedRevision()==0);
}
static void invalid_storage_and_failed_submission_do_not_claim_presentation() {
    Path p; HomeState state; const auto view=homeView(state,1,"",HomeFocus::Primary);
    LocalPresenter bad(p.display,p.rasterizer,p.wire.data(),3839);
    CHECK(bad.queue(view)==0 && bad.tick(1)==DisplayResult::Invalid && p.panel.calls==0);
    LocalPresenter null(p.display,p.rasterizer,nullptr,p.wire.size());
    CHECK(null.queue(view)==0 && null.tick(1)==DisplayResult::Invalid);
    p.panel.reject=true; CHECK(p.presenter.queue(view));
    CHECK(p.presenter.tick(1)==DisplayResult::Fault && p.presenter.presentedRevision()==0);
    CHECK(p.presenter.tick(2)==DisplayResult::Fault && p.panel.calls==1 && p.panel.closes==0);
}
static void local_page_waits_for_previous_display_owner_completion() {
    Path p; p.wire.fill(0xA5);
    CHECK(p.display.present({0,0,320,6},p.wire.data(),p.wire.size())==DisplayResult::Ok);
    HomeState state; CHECK(p.presenter.queue(homeView(state,1,"",HomeFocus::Primary)));
    CHECK(p.presenter.tick(1)==DisplayResult::Busy);
    CHECK(std::all_of(p.wire.begin(),p.wire.end(),[](auto b){return b==0xA5;}));
    CHECK(p.presenter.presentedRevision()==0 && p.panel.calls==1);
    p.panel.ready=true; CHECK(p.display.pollCompletion()==DisplayResult::Ok); p.panel.captured.clear();
    CHECK(p.presenter.tick(2)==DisplayResult::Busy && p.panel.calls==2);
    p.finishFrame(); CHECK(p.presenter.presentedRevision()!=0);
}
static void complete_menu_snapshot_retains_navigation_identity() {
    Path p; LocalNavigation nav; nav.open(false); MenuContext context{11,false};
    const auto view=menuView(nav,context); const auto revision=p.presenter.queue(view);
    CHECK(revision!=0 && !p.presenter.presentedMenu()); p.presenter.tick(p.clock++);
    p.finishFrame(); CHECK(p.presenter.presentedRevision()==revision);
    const auto shown=p.presenter.presentedMenu(); CHECK(shown && !p.presenter.presentedHome() && !p.presenter.presentedSetup());
    CHECK(shown->identity.navigation==view.identity.navigation && shown->identity.context.generation==11);
    CHECK(p.panel.captured==raster(view));
}
static void session_controls_cannot_be_queued_on_external_tft() {
    Path p; p.wire.fill(0xA5); LocalNavigation nav; nav.open(true);
    CHECK(p.presenter.queue(menuView(nav,MenuContext{11,true}))==0);
    CHECK(p.presenter.tick(1)==DisplayResult::Ok && p.panel.calls==0);
    CHECK(std::all_of(p.wire.begin(),p.wire.end(),[](auto b){return b==0xA5;}));
}
static std::vector<std::uint16_t> hudPixels;
static unsigned hudCalls;
static bool hudReject;
static bool hudWrite(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count) {
    CHECK(top+rows<=113 && count==240*rows && rows>=1 && rows<=6);
    ++hudCalls;
    if(hudReject) return false;
    hudPixels.resize(240*113);std::copy_n(pixels,count,hudPixels.data()+top*240);return true;
}
static void operational_hud_uses_the_same_copied_strip_owner_without_menu_state() {
    Path p; std::array<std::uint16_t,1440> pixels;HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear();hudCalls=0;hudReject=false;
    OperationalHudView view;view.input.mode=RemoteMode::Control;view.zoomPercent=150;const auto expected=view;
    const auto revision=hud.queue(view,0);CHECK(revision);
    view.input.mode=RemoteMode::Type;
    for(unsigned i=0;i<18;++i)CHECK(hud.tick()==DisplayResult::Busy);
    CHECK(hud.tick()==DisplayResult::Ok && hud.presentedRevision()==revision && hudCalls==19);
    CHECK(!hud.presented() && !hud.presentedSetup() && !hud.presentedAccess());
    std::vector<std::uint16_t> reference(240*113);
    for(unsigned y=0;y<113;y+=6)CHECK(p.rasterizer.renderHud(expected,0,y,std::min(6u,113-y),reference.data()+y*240,reference.size()-y*240));
    CHECK(hudPixels==reference && p.panel.calls==0);
}
static void hud_pipeline_latches_whole_page_and_shares_one_rasterizer() {
    Path p; std::array<std::uint16_t,1440> pixels;
    HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear(); hudCalls=0; hudReject=false;
    LocalNavigation nav; nav.open(true); MenuContext context{12,true}; auto view=menuView(nav,context);
    const auto first=hud.queue(view,2800); CHECK(first && hudCalls==0);
    std::strcpy(view.rows[0].label,"mutated-caller");
    for(unsigned i=0;i<18;++i) { CHECK(hud.tick()==DisplayResult::Busy); CHECK(!hud.presented()); }
    CHECK(hud.tick()==DisplayResult::Ok && hudCalls==19 && hudPixels.size()==240*113);
    CHECK(hud.presentedRevision()==first && std::strcmp(hud.presented()->rows[0].label,"Microphone")==0);
    CHECK(p.presenter.queue(view)==0 && p.panel.calls==0);
    HomeState home; CHECK(p.presenter.queue(homeView(home,0,"",HomeFocus::Primary)));
    CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy); p.finishFrame();
    CHECK(p.presenter.presentedHome() && hud.presentedRevision()==first);
    hud.tick(); CHECK(hudCalls==19);
}
static void hud_queued_update_does_not_replace_half_a_frame_or_publish_failed_strip() {
    Path p; std::array<std::uint16_t,1440> pixels;
    HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear(); hudCalls=0; hudReject=false;
    LocalNavigation nav; nav.open(true); MenuContext context{13,true}; auto view=menuView(nav,context);
    const auto first=hud.queue(view,0); CHECK(hud.tick()==DisplayResult::Busy);
    const auto skipped=hud.queue(view,1000);view.position=1;view.rows[0].selected=false;view.rows[1].selected=true;
    const auto last=hud.queue(view,2000); CHECK(last!=skipped);
    for(unsigned i=1;i<19;++i) hud.tick();
    CHECK(hud.presentedRevision()==first && hud.presented()->position==0);
    hudPixels.clear();hudReject=true;DisplayResult rejected=DisplayResult::Busy;
    for(unsigned n=0;n<19 && rejected!=DisplayResult::Fault;++n)rejected=hud.tick();
    CHECK(rejected==DisplayResult::Fault);
    CHECK(hud.presentedRevision()==first && hud.queue(view,3000)==0);
    const auto calls=hudCalls; CHECK(hud.tick()==DisplayResult::Fault && hudCalls==calls);
    auto offline=view; offline.identity.context.inSession=false;
    HudPresenter other(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    CHECK(other.queue(offline,0)==0);
    HudPresenter bad(p.rasterizer,hudWrite,pixels.data(),1439); CHECK(bad.queue(view,0)==0);
}
static void hud_setup_preserves_page_request_and_cannot_reach_tft() {
    Path p; std::array<std::uint16_t,1440> pixels;
    HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    WifiSetupView setup; setup.inSession=true; setup.request=42; setup.page=WifiSetupPage::Password;
    setup.title=WifiText::Password; setup.secret=true; std::strcpy(setup.value,"********");
    CHECK(p.presenter.queue(setup)==0 && p.panel.calls==0);
    hudPixels.clear(); hudCalls=0; hudReject=false;
    const auto revision=hud.queue(setup,2800); CHECK(revision && !hud.presentedSetup());
    setup.request=43; std::strcpy(setup.value,"changed");
    for(unsigned i=0;i<19;++i) hud.tick();
    CHECK(!hud.presented() && hud.presentedRevision()==revision);
    CHECK(hud.presentedSetup() && hud.presentedSetup()->request==42);
    CHECK(std::strcmp(hud.presentedSetup()->value,"********")==0);
    setup.inSession=false; CHECK(hud.queue(setup,0)==0);
}
static void access_snapshot_latches_confirmation_identity_on_the_correct_display() {
    Path p; AccessView view; view.identity={41,AccessPage::Confirm,AccessField::None};
    std::strcpy(view.title,"Save desktop code?"); std::strcpy(view.label,"Used on the next connection");
    const auto tft=p.presenter.queue(view); CHECK(tft && !p.presenter.presentedAccess());
    p.presenter.tick(p.clock++); p.finishFrame(); CHECK(p.presenter.presentedRevision()==tft);
    CHECK(p.presenter.presentedAccess() && p.presenter.presentedAccess()->identity.revision==41);
    CHECK(p.panel.captured==raster(view));
    std::array<std::uint16_t,1440> pixels; HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    CHECK(hud.queue(view,0)==0); view.inSession=true; CHECK(p.presenter.queue(view)==0);
    hudPixels.clear(); hudCalls=0; hudReject=false;
    const auto revision=hud.queue(view,0); CHECK(revision && !hud.presentedAccess()); view.identity.revision=42;
    for(unsigned i=0;i<18;++i) { CHECK(hud.tick()==DisplayResult::Busy); CHECK(!hud.presentedAccess()); }
    CHECK(hud.tick()==DisplayResult::Ok && hud.presentedRevision()==revision);
    CHECK(hud.presentedAccess() && hud.presentedAccess()->identity.revision==41 && !hud.presentedSetup());
}
struct LocalMemory : BlobPort {
    std::vector<std::uint8_t> durable,pending; unsigned writes=0;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size(); if(!size) return BlobResult::Missing;
        CHECK(size<=capacity); std::copy(durable.begin(),durable.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override { ++writes; pending.assign(data,data+size); return BlobResult::Ok; }
    BlobResult commit() override { durable=pending; return BlobResult::Ok; }
};
struct NoLocalStation : StationPort {
    bool stop(std::uint32_t) override { CHECK(false); return false; }
    bool start(const WifiProfile&,std::uint32_t) override { CHECK(false); return false; }
};
struct NoLocalScan : WifiScanPort {
    bool start(std::uint32_t,std::uint32_t,const WifiScanKnown&) override { CHECK(false); return false; }
    void cancel(std::uint32_t) override { CHECK(false); }
    WifiScanSnapshot observe(std::uint32_t) override { CHECK(false); return {}; }
};
static void application_confirmation_uses_only_the_completed_hud_frame(bool damaged=false) {
    Path p; LocalMemory networkMemory,accessMemory; WifiSettingsStore networks(networkMemory); WifiProfiles profiles;
    AccessSettings settings; AccessSettingsStore credentials(accessMemory); AccessSetup access(credentials,settings);
    if(damaged)accessMemory.durable={1};
    HomeState home; SessionState session; NoLocalStation station; NoLocalScan scan;
    NetworkRuntime runtime(station,scan,networks,profiles,home,session); WifiSetup wifi(networks,profiles);
    SessionNetworkSetup pending(runtime); LocalApplication app(home,runtime,wifi,access,pending,"sample-8089.app.github.dev");
    home.network(true); const auto token=session.begin(); CHECK(session.transportConnected(token) && session.authenticated(token));
    CHECK(session.negotiated(token) && session.imagePresented(token) && app.sessionAcquired(token));
    std::array<std::uint16_t,1440> pixels; HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear(); hudCalls=0; hudReject=false; LocalKeys keys;
    const auto shown=[&]()->LocalFrame {
        if(const auto* view=hud.presentedAccess()) return *view;
        if(const auto* view=hud.presented()) return *view;
        return {};
    };
    const auto paint=[&] {
        const auto view=app.frame(p.clock);
        if(const auto* menu=std::get_if<MenuView>(&view)) CHECK(hud.queue(*menu,0));
        else { const auto* editor=std::get_if<AccessView>(&view); CHECK(editor && hud.queue(*editor,0)); }
        hudPixels.clear(); for(unsigned i=0;i<19;++i) CHECK(hud.tick()!=DisplayResult::Fault);
    };
    const auto press=[&](Key key) {
        const auto frame=shown(); CHECK(app.accept(keys.accept({0,key,KeyEdge::Down}),frame,p.clock++).consumed);
        app.accept(keys.accept({0,key,KeyEdge::Up}),frame,p.clock++);
    };
    app.gesture(ControlGesture::Open); paint(); for(unsigned i=0;i<3;++i) press(Key::Tab);
    press(Key::Enter); paint(); press(Key::Enter); paint(); for(unsigned i=0;i<3;++i) press(Key::Tab);
    press(Key::Enter); paint(); CHECK(hud.presentedAccess()->identity.page==AccessPage::Editing);
    for(const char* at="sample-code";*at;++at) {
        LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*at; app.accept(key,shown(),p.clock++);
    }
    press(Key::Enter); CHECK(access.view().identity.page==AccessPage::Confirm);
    press(Key::Enter); CHECK(accessMemory.writes==0);
    CHECK(hud.queue(access.view(true),0)); hudPixels.clear();
    for(unsigned i=0;i<18;++i) CHECK(hud.tick()==DisplayResult::Busy);
    press(Key::Enter); CHECK(accessMemory.writes==0 && hud.presentedAccess()->identity.page==AccessPage::Editing);
    CHECK(hud.tick()==DisplayResult::Ok && hud.presentedAccess()->identity.page==AccessPage::Confirm);
    press(Key::Enter);
    if(damaged) {
        CHECK(!accessMemory.writes && access.view().recovery);
        press(Key::Enter);CHECK(!accessMemory.writes);
        const auto warningRevision=hud.queue(access.view(true),0);CHECK(warningRevision);
        press(Key::Enter);CHECK(!accessMemory.writes && !hud.presentedAccess()->recovery);
        for(unsigned i=0;i<20 && hud.presentedRevision()!=warningRevision;++i)CHECK(hud.tick()!=DisplayResult::Fault);
        CHECK(hud.presentedRevision()==warningRevision && hud.presentedAccess()->recovery);
        press(Key::Enter);
    }
    CHECK(accessMemory.writes==1 && access.outcome()==AccessOutcome::Saved);
    CHECK(session.phase()==SessionPhase::Active && p.panel.calls==0 && std::strcmp(settings.desktopPin,"sample-code")==0);
}
static void wifi_recovery_waits_for_the_completed_hud_warning_and_keeps_linux_running() {
    Path p;LocalMemory networkMemory,accessMemory;networkMemory.durable={1};WifiSettingsStore networks(networkMemory);WifiProfiles profiles;
    AccessSettings settings;AccessSettingsStore credentials(accessMemory);AccessSetup access(credentials,settings);
    HomeState home;SessionState session;NoLocalStation station;NoLocalScan scan;
    NetworkRuntime runtime(station,scan,networks,profiles,home,session);WifiSetup wifi(networks,profiles);
    wifi.observeArchive(networks.load(profiles));SessionNetworkSetup pending(runtime);LocalApplication app(home,runtime,wifi,access,pending,"");
    home.network(true);const auto token=session.begin();CHECK(session.transportConnected(token) && session.authenticated(token));
    CHECK(session.negotiated(token) && session.imagePresented(token) && app.sessionAcquired(token));
    std::array<std::uint16_t,1440> pixels;HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear();hudCalls=0;hudReject=false;LocalKeys keys;
    const auto shown=[&]()->LocalFrame {if(const auto* v=hud.presentedSetup())return *v;if(const auto* v=hud.presented())return *v;return {};};
    const auto paint=[&] {
        const auto view=app.frame(p.clock);
        if(const auto* menu=std::get_if<MenuView>(&view))CHECK(hud.queue(*menu,0));
        else CHECK(hud.queue(std::get<WifiSetupView>(view),0));
        hudPixels.clear();for(unsigned i=0;i<19;++i)CHECK(hud.tick()!=DisplayResult::Fault);
    };
    const auto press=[&](Key key){const auto view=shown();app.accept(keys.accept({0,key,KeyEdge::Down}),view,p.clock++);app.accept(keys.accept({0,key,KeyEdge::Up}),view,p.clock++);};
    app.gesture(ControlGesture::Open);paint();for(unsigned i=0;i<3;++i)press(Key::Tab);
    press(Key::Enter);paint();press(Key::Enter);paint();press(Key::Enter);
    const WifiScanEntry entry[]={{"next",-40,false}};CHECK(wifi.scanned(wifi.scanRequest(),entry,1,1,true));paint();press(Key::Enter);paint();
    LocalKey letter;letter.event={0,Key::A,KeyEdge::Down};letter.text='a';app.accept(letter,shown(),p.clock++);
    press(Key::Enter);CHECK(wifi.page()==WifiSetupPage::ConfirmRecovery);press(Key::Enter);CHECK(wifi.page()==WifiSetupPage::ConfirmRecovery);
    CHECK(hud.queue(std::get<WifiSetupView>(app.frame(p.clock)),0));hudPixels.clear();
    for(unsigned i=0;i<18;++i)CHECK(hud.tick()==DisplayResult::Busy);
    press(Key::Enter);CHECK(wifi.page()==WifiSetupPage::ConfirmRecovery && !pending.confirmationPending());
    CHECK(hud.tick()==DisplayResult::Ok && hud.presentedSetup()->page==WifiSetupPage::ConfirmRecovery);
    press(Key::Enter);CHECK(pending.confirmationPending() && !pending.deferred());
    press(Key::Enter);CHECK(pending.confirmationPending() && !pending.deferred()); // Old warning cannot confirm the queued-change page.
    paint();press(Key::Enter);CHECK(pending.deferred() && !networkMemory.writes && !p.panel.calls && session.phase()==SessionPhase::Active);
}
static void initial_network_selection_and_password_are_presented_only_on_the_large_tft() {
    Path p; LocalMemory networkMemory,accessMemory; WifiSettingsStore networks(networkMemory); WifiProfiles profiles;
    AccessSettings settings; AccessSettingsStore credentials(accessMemory); AccessSetup access(credentials,settings);
    HomeState home; SessionState session; NoLocalStation station; NoLocalScan scan;
    NetworkRuntime runtime(station,scan,networks,profiles,home,session); WifiSetup wifi(networks,profiles);
    SessionNetworkSetup pending(runtime); LocalApplication app(home,runtime,wifi,access,pending,"sample-8089.app.github.dev");
    LocalKeys keys; std::array<std::uint16_t,1440> pixels;
    HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    const auto homeFrame=std::get<HomeView>(app.frame(p.clock)); CHECK(p.presenter.queue(homeFrame));
    p.presenter.tick(p.clock++); p.finishFrame(); CHECK(p.presenter.presentedHome());
    const auto press=[&](const LocalFrame& shown) {
        CHECK(app.accept(keys.accept({0,Key::Enter,KeyEdge::Down}),shown,p.clock++).consumed);
        app.accept(keys.accept({0,Key::Enter,KeyEdge::Up}),shown,p.clock++);
    };
    press(LocalFrame{*p.presenter.presentedHome()}); CHECK(wifi.page()==WifiSetupPage::Scanning);
    const auto paint=[&] {
        const auto view=std::get<WifiSetupView>(app.frame(p.clock));
        CHECK(!app.inSession() && !view.inSession && hud.queue(view,0)==0);
        p.panel.captured.clear(); CHECK(p.presenter.queue(view)); p.presenter.tick(p.clock++); p.finishFrame();
        CHECK(p.presenter.presentedSetup() && p.presenter.presentedSetup()->page==view.page);
        CHECK(p.panel.captured==raster(view) && hud.presentedRevision()==0);
    };
    paint(); const WifiScanEntry entries[]={{"observed-network",-40,false}};
    CHECK(wifi.scanned(wifi.scanRequest(),entries,1,1,true)); paint();
    press(LocalFrame{*p.presenter.presentedSetup()}); CHECK(wifi.page()==WifiSetupPage::Password); paint();
    CHECK(session.phase()==SessionPhase::Idle && networkMemory.writes==0);
}
static void calibration_target_is_not_published_before_final_dma_completion() {
    Path p;CalibrationView view;view.revision=17;view.offer=false;
    view.pen.stage=PenCalibrationStage::Fitting;view.pen.run=1;view.pen.target=2;
    view.pen.total=9;view.pen.crosshair={16,16};
    CHECK(p.presenter.queue(view));CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);
    CHECK(!p.presenter.presentedCalibration());
    for(unsigned i=0;i<39;++i) {p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);}
    CHECK(!p.presenter.presentedCalibration());p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Ok);
    CHECK(p.presenter.presentedCalibration()->revision==17 && p.presenter.presentedCalibration()->pen.target==2);
    CHECK(p.panel.captured==raster(view));CHECK(p.presenter.suspend()==DisplayResult::Ok && !p.presenter.presentedCalibration());
}
static void device_recovery_consent_waits_for_the_correct_complete_display() {
    Path p;LocalMemory memory;memory.durable={1};DeviceSettingsStore store(memory);DeviceSettings applied;DeviceRecovery owner(store,applied);
    CHECK(owner.save()==BlobResult::Corrupt);const auto initial=owner.view();
    CHECK(p.presenter.queue(initial) && !p.presenter.presentedDeviceRecovery());CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);
    for(unsigned i=0;i<39;++i){p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);}
    CHECK(!p.presenter.presentedDeviceRecovery());owner.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},{});CHECK(!memory.writes);
    p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Ok && p.panel.captured==raster(initial));
    CHECK(p.presenter.presentedDeviceRecovery()->revision==initial.revision);
    owner.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},*p.presenter.presentedDeviceRecovery());CHECK(memory.writes==1 && !owner.active());
    LocalMemory smallMemory;smallMemory.durable={1};DeviceSettingsStore smallStore(smallMemory);DeviceRecovery smallOwner(smallStore,applied);
    CHECK(smallOwner.save()==BlobResult::Corrupt);const auto small=smallOwner.view(true);CHECK(!p.presenter.queue(small));
    std::array<std::uint16_t,1440> pixels;HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear();hudCalls=0;hudReject=false;CHECK(hud.queue(small,0) && !hud.presentedDeviceRecovery());
    for(unsigned i=0;i<18;++i)CHECK(hud.tick()==DisplayResult::Busy);
    CHECK(!hud.presentedDeviceRecovery());smallOwner.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},{});CHECK(!smallMemory.writes);
    CHECK(hud.tick()==DisplayResult::Ok && hud.presentedDeviceRecovery()->revision==small.revision);
    smallOwner.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},*hud.presentedDeviceRecovery());CHECK(smallMemory.writes==1 && !smallOwner.active());
    CHECK(!hud.queue(initial,0) && p.panel.calls==40);
}
static void guide_identity_is_published_only_after_the_correct_display_completes() {
    Path p;Guide guide(LocalRasterizer::guideTextWidth);CHECK(guide.open(false));const auto initial=guide.view();
    CHECK(p.presenter.queue(initial) && !p.presenter.presentedGuide());
    CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);
    for(unsigned i=0;i<39;++i){p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);}
    CHECK(!p.presenter.presentedGuide());p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Ok);
    CHECK(p.presenter.presentedGuide()->revision==initial.revision && p.panel.captured==raster(initial));
    CHECK(guide.open(true));const auto small=guide.view();CHECK(!p.presenter.queue(small));
    std::array<std::uint16_t,1440> pixels;HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
    hudPixels.clear();hudCalls=0;hudReject=false;CHECK(hud.queue(small,0) && !hud.presentedGuide());
    for(unsigned i=0;i<18;++i)CHECK(hud.tick()==DisplayResult::Busy);
    CHECK(!hud.presentedGuide() && hud.tick()==DisplayResult::Ok && hud.presentedGuide()->revision==small.revision);
    CHECK(!hud.queue(initial,0));
}
static void events_acknowledge_only_the_fully_displayed_log_on_its_owned_screen() {
    for(bool small:{false,true}) {
        Path p;DiagnosticLog log;CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,3,200));
        DiagnosticDocument doc(LocalRasterizer::guideTextWidth);doc.update({},log.snapshot());CHECK(doc.open(DiagnosticDocumentKind::Events,small));
        const auto initial=doc.view();std::array<std::uint16_t,1440> pixels;HudPresenter hud(p.rasterizer,hudWrite,pixels.data(),pixels.size());
        hudPixels.clear();hudCalls=0;hudReject=false;
        if(small) {
            CHECK(!p.presenter.queue(initial) && hud.queue(initial,0));
            for(unsigned n=0;n<18;++n)CHECK(hud.tick()==DisplayResult::Busy);
            CHECK(!hud.presentedDiagnostic() && !p.presenter.presentedDiagnostic());
        }else {
            CHECK(!hud.queue(initial,0) && p.presenter.queue(initial));CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);
            for(unsigned n=0;n<39;++n){p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Busy);}
            CHECK(!p.presenter.presentedDiagnostic());
        }
        CHECK(log.snapshot().notice && log.fault(DiagnosticArea::Storage,DiagnosticFault::StorageCommit,9,300));
        doc.update({},log.snapshot());
        if(small)CHECK(hud.tick()==DisplayResult::Ok);
        else {p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)==DisplayResult::Ok);CHECK(p.panel.captured==raster(initial));}
        const auto* shown=small?hud.presentedDiagnostic():p.presenter.presentedDiagnostic();CHECK(shown && shown->logRevision==initial.logRevision);
        CHECK(!log.markRead(shown->logRevision) && log.snapshot().notice);
        if(small){
            const auto revision=hud.queue(doc.view(),0);CHECK(revision);
            for(unsigned n=0;n<20 && hud.presentedRevision()!=revision;++n)CHECK(hud.tick()!=DisplayResult::Fault);
            CHECK(hud.presentedRevision()==revision);
        }else {
            const auto revision=p.presenter.queue(doc.view());CHECK(revision);
            for(unsigned n=0;n<41 && p.presenter.presentedRevision()!=revision;++n){p.panel.ready=true;CHECK(p.presenter.tick(p.clock++)!=DisplayResult::Fault);}
            CHECK(p.presenter.presentedRevision()==revision && p.panel.framebuffer==raster(doc.view()));
        }
        shown=small?hud.presentedDiagnostic():p.presenter.presentedDiagnostic();CHECK(shown && log.markRead(shown->logRevision) && !log.snapshot().notice);
    }
}
int main() {
    events_acknowledge_only_the_fully_displayed_log_on_its_owned_screen();
    device_recovery_consent_waits_for_the_correct_complete_display();
    guide_identity_is_published_only_after_the_correct_display_completes();
    calibration_target_is_not_published_before_final_dma_completion();
    operational_hud_uses_the_same_copied_strip_owner_without_menu_state();
    desktop_handoff_fences_local_dma_and_never_replays_old_local_frames();
    handoff_cleanup_observes_late_dma_even_after_a_local_timeout();
    whole_frame_completion_and_real_raster_pixels_agree();
    queued_page_replacement_cannot_modify_active_or_last_complete_frame();
    timeout_keeps_unknown_dma_storage_and_rejects_new_work();
    invalid_storage_and_failed_submission_do_not_claim_presentation();
    local_page_waits_for_previous_display_owner_completion();
    complete_menu_snapshot_retains_navigation_identity();
    session_controls_cannot_be_queued_on_external_tft();
    hud_pipeline_latches_whole_page_and_shares_one_rasterizer();
    hud_queued_update_does_not_replace_half_a_frame_or_publish_failed_strip();
    hud_setup_preserves_page_request_and_cannot_reach_tft();
    access_snapshot_latches_confirmation_identity_on_the_correct_display();
    application_confirmation_uses_only_the_completed_hud_frame();
    application_confirmation_uses_only_the_completed_hud_frame(true);
    wifi_recovery_waits_for_the_completed_hud_warning_and_keeps_linux_running();
    initial_network_selection_and_password_are_presented_only_on_the_large_tft();
    std::puts("Local presentation: 22 real-rasterizer/owned-display/HUD/application scenarios passed (simulated panel I/O).");
}
