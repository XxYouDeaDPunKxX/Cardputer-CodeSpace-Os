#include "csos/access_storage.hpp"
#include "csos/board.hpp"
#include "csos/control_worker.hpp"
#include "csos/desktop_probe.hpp"
#include "csos/desktop_session.hpp"
#include "csos/desktop_presentation.hpp"
#include "csos/desktop_audio.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/device_storage.hpp"
#include "csos/device_resources.hpp"
#include "csos/storage_diagnostic.hpp"
#include "csos/calibration_storage.hpp"
#include "csos/external_devices.hpp"
#include "csos/local_renderer.hpp"
#include "csos/diagnostic_document.hpp"
#include "csos/wifi_station.hpp"
#include "csos/wifi_storage.hpp"
#include "freertos/FreeRTOS.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
void runApplication();
static std::uint32_t now;
static unsigned boardMessages,workerStarts,scanStarts,radioStarts,radioStops;
static bool online;
static bool touchMode;
static bool menuTouchMode,menuDone;
static bool guideMode,guideSeen,guideNextSeen,guideHomeSeen;
static bool guideTouchMode;
static bool diagnosticMode,diagnosticSeen,diagnosticNextSeen;
static DiagnosticDocumentKind diagnosticKind;
static unsigned diagnosticResourceCalls;
static void observedDiagnosticFrame(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        DiagnosticFacts facts;facts.batteryPercent=75;facts.device.available=facts.device.detailedAvailable=true;
        facts.device.cpuPercent=42;facts.device.freeInternalBytes=65536;facts.device.minimumInternalBytes=32768;facts.device.largestInternalBytes=16384;
        DiagnosticDocument doc(LocalRasterizer::guideTextWidth);doc.update(facts,{});CHECK(doc.open(diagnosticKind,false));
        std::array<std::vector<std::uint8_t>,2> images;LocalRasterizer renderer;
        for(unsigned n=0;n<2;++n){images[n].resize(320*240*2);
            for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(doc.view(),row,6,images[n].data()+row*640,3840));
            doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},doc.view());}
        return images;
    }();
    if(frame==expected[0])diagnosticSeen=true;
    if(frame==expected[1])diagnosticNextSeen=true;
}
static bool accessRecoveryMode,accessRecoverySeen;
static bool deviceRecoveryMode,deviceRecoverySeen,deviceRecoveryCancel,deviceRecoveryRetry,deviceRecoveryFailureSeen;
static unsigned deviceRecoveryShownAt,deviceRecoveryFailureAt;
static void observedDeviceRecovery(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        struct Damaged : BlobPort {
            BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override{size=0;return BlobResult::Corrupt;}
            BlobResult write(const std::uint8_t*,std::size_t) override{CHECK(false);return BlobResult::WriteFailed;}
            BlobResult commit() override{CHECK(false);return BlobResult::CommitFailed;}
        } port;
        DeviceSettings applied{10,9,1,4};DeviceSettingsStore store(port);DeviceRecovery owner(store,applied);CHECK(owner.save()==BlobResult::Corrupt);
        auto view=owner.view();LocalRasterizer renderer;std::array<std::vector<std::uint8_t>,2> images;
        for(unsigned n=0;n<2;++n){if(n){view.result=BlobResult::CommitFailed;std::strcpy(view.title,"Device commit failed");}
            images[n].resize(320*240*2);for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(view,row,6,images[n].data()+row*640,3840));}
        return images;
    }();
    if(frame==expected[0] && !deviceRecoverySeen){deviceRecoverySeen=true;deviceRecoveryShownAt=now;}
    if(frame==expected[1] && !deviceRecoveryFailureSeen){deviceRecoveryFailureSeen=true;deviceRecoveryFailureAt=now;}
}
static bool wifiRecoveryMode,wifiRecoverySeen;
static unsigned wifiRecoveryShownAt;
static void observedWifiRecovery(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        WifiSetupView view;view.page=WifiSetupPage::ConfirmRecovery;view.request=1;
        view.title=WifiText::ReplaceArchive;view.help=WifiText::RecoveryHelp;std::strcpy(view.label,"observed-network");
        LocalRasterizer renderer;std::vector<std::uint8_t> image(320*240*2);
        for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(view,row,6,image.data()+row*640,3840));
        return image;
    }();
    if(frame==expected && !wifiRecoverySeen){wifiRecoverySeen=true;wifiRecoveryShownAt=now;}
}
static unsigned accessRecoveryShownAt;
static void observedAccessRecovery(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        AccessView view;view.identity.page=AccessPage::Confirm;view.recovery=true;
        std::strcpy(view.title,"Replace access archive?");
        std::strcpy(view.recoveryLines[0],"Access data is damaged.");
        std::strcpy(view.recoveryLines[1],"Save new desktop code?");
        std::strcpy(view.recoveryLines[2],"Other archives kept.");
        LocalRasterizer renderer;std::vector<std::uint8_t> image(320*240*2);
        for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(view,row,6,image.data()+row*640,3840));
        return image;
    }();
    if(frame==expected && !accessRecoverySeen){accessRecoverySeen=true;accessRecoveryShownAt=now;}
}
static std::uint32_t guideSeenAt;
static void observedGuideFrame(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        Guide guide(LocalRasterizer::guideTextWidth);CHECK(guide.open(false));
        std::array<std::vector<std::uint8_t>,3> images;LocalRasterizer renderer;
        const auto add=[&](unsigned n,const auto& view){images[n].resize(320*240*2);
            for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(view,row,6,images[n].data()+row*640,3840));};
        add(0,guide.view());guide.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},guide.view());add(1,guide.view());
        HomeState home;add(2,homeView(home,0,"",HomeFocus::Manage));return images;
    }();
    if(frame==expected[0]){guideSeen=true;if(!guideSeenAt)guideSeenAt=now;}
    if(frame==expected[1])guideNextSeen=true;
    if(guideNextSeen && frame==expected[2])guideHomeSeen=true;
}
static unsigned menuStep,menuShownAt;
static std::vector<unsigned> menuBrightness;
static void observedMenuFrame(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        std::array<std::vector<std::uint8_t>,8> images;
        MenuContext context{0,false,false,false};LocalNavigation nav;
        LocalKey key;key.event={0,Key::Enter,KeyEdge::Down};
        LocalRasterizer renderer;
        const auto add=[&](unsigned n,const auto& view) {images[n].resize(320*240*2);
            for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(view,row,6,images[n].data()+row*640,3840));};
        const auto screens=[&](unsigned brightness) {
            auto view=menuView(nav,context);
            for(auto& row:view.rows) {
                if(row.action==LocalAction::TftBrightness)std::snprintf(row.detail,sizeof row.detail,"%u%%",brightness);
                if(row.action==LocalAction::HudBrightness)std::strcpy(row.detail,"100%");
                if(row.action==LocalAction::BlankTft)std::strcpy(row.detail,"On");
                if(row.action==LocalAction::Quality)std::strcpy(row.detail,"Normal");
            }
            return view;
        };
        HomeState home;add(0,homeView(home,0,"",HomeFocus::Primary));
        nav.open(false);add(1,menuView(nav,context));
        nav.choose(1,nav.snapshot(context),context);add(2,screens(100));
        nav.choose(0,nav.snapshot(context),context);auto light=menuView(nav,context);light.brightnessPercent=100;add(3,light);
        light.brightnessPercent=90;add(4,light);
        key.event.key=Key::Grave;nav.accept(key,nav.snapshot(context),context);add(5,screens(90));
        nav.accept(key,nav.snapshot(context),context);add(6,menuView(nav,context));
        add(7,homeView(home,0,"",HomeFocus::Manage));return images;
    }();
    if(!menuShownAt && frame==expected[0])menuShownAt=now;
    if(menuStep<7 && frame==expected[menuStep+1]){++menuStep;menuShownAt=now;if(menuStep==7)menuDone=true;}
}
static unsigned pickerShownAt,passwordShownAt;
static void observedTouchFrame(const std::vector<std::uint8_t>& frame) {
    static const auto expected=[] {
        WifiSetupView picker;picker.page=WifiSetupPage::Networks;picker.title=WifiText::Networks;picker.help=WifiText::ListHelp;
        picker.total=picker.rowCount=3;std::strcpy(picker.rows[0].label,"observed-network");
        std::strcpy(picker.rows[0].detail,"-40 dBm");picker.rows[0].selected=true;
        std::strcpy(picker.rows[1].label,"Enter network name");std::strcpy(picker.rows[2].label,"Forget a saved network");
        WifiSetupView password;password.page=WifiSetupPage::Password;password.title=WifiText::Password;
        password.help=WifiText::SecretHelp;password.secret=true;std::strcpy(password.label,"observed-network");
        std::array<std::vector<std::uint8_t>,2> images;LocalRasterizer renderer;
        const WifiSetupView views[]{picker,password};
        for(unsigned n=0;n<2;++n) {images[n].resize(320*240*2);
            for(unsigned row=0;row<240;row+=6)CHECK(renderer.render(views[n],row,6,images[n].data()+row*640,3840));}
        return images;
    }();
    if(!pickerShownAt && frame==expected[0])pickerShownAt=now;
    if(!passwordShownAt && frame==expected[1])passwordShownAt=now;
}
struct Finished {};
struct Panel : DisplayPort {
    std::vector<std::uint8_t> filling,complete; bool pending=false;
    bool initialize() override { return true; }
    bool beginImage(PixelRegion) override { CHECK(!pending);return true; }
    void endImage() override { CHECK(!pending); }
    bool setBrightness(std::uint8_t value) override {
        if(menuTouchMode || deviceRecoveryMode)menuBrightness.push_back(value);else CHECK(value==255);return true;
    }
    bool submit(PixelRegion region,const std::uint8_t* data,std::size_t size) override {
        CHECK(!pending && region.x==0 && region.width==320 && region.height>0 && region.height<=16 && size==std::size_t(region.width*region.height*2));
        // The panel retains unchanged pixels between partial transfers.
        filling.resize(320*240*2);
        std::copy_n(data,size,filling.data()+region.y*640);pending=true;return true;
    }
    bool completed() override { CHECK(pending); pending=false; if(filling.size()==320*240*2) {complete=filling;if(touchMode)observedTouchFrame(complete);if(menuTouchMode)observedMenuFrame(complete);if(guideMode)observedGuideFrame(complete);if(diagnosticMode)observedDiagnosticFrame(complete);if(accessRecoveryMode)observedAccessRecovery(complete);if(wifiRecoveryMode)observedWifiRecovery(complete);if(deviceRecoveryMode)observedDeviceRecovery(complete);} return true; }
    bool readTouch(RawTouch& out) override {
        CHECK(!pending);out={};
        if(guideTouchMode && guideSeenAt && now>=guideSeenAt+40 && now<guideSeenAt+240)out={true,450,2250,300,true};
        if(menuTouchMode && menuStep<7 && menuShownAt && now>=menuShownAt+60 && now<menuShownAt+260) {
            static constexpr unsigned x[]{250,20,20,18,290,290,290};
            static constexpr unsigned y[]{190,90,50,175,12,12,12};
            out={true,std::uint16_t(x[menuStep]*10),std::uint16_t(y[menuStep]*10),300,true};
        }
        if(touchMode && now>=250 && now<550)out={true,1000,1900,300,true};
        if(touchMode && pickerShownAt && now>=pickerShownAt+60 && now<pickerShownAt+260)out={true,1000,500,300,true};
        return true;
    }
    bool close() override { CHECK(!pending); return true; }
} panel;
static ExternalDisplay display{panel};
struct Memory : BlobPort {
    std::vector<std::uint8_t> saved,pending; unsigned writes=0;
    bool failFirstCommit=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=saved.size(); if(!size) return BlobResult::Missing;
        CHECK(size<=capacity); std::copy(saved.begin(),saved.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override { ++writes; pending.assign(data,data+size); return BlobResult::Ok; }
    BlobResult commit() override {if(failFirstCommit && writes==1)return BlobResult::CommitFailed;saved=pending;return BlobResult::Ok;}
} wifiMemory,accessMemory,deviceMemory,calibrationMemory;
static WifiSettingsStore wifiStore{wifiMemory}; static AccessSettingsStore accessStore{accessMemory};
static DeviceSettingsStore deviceStore{deviceMemory};
static CalibrationStore calibrationStore{calibrationMemory};
struct Radio : StationPort {
    StationObservation observation{};
    bool stop(std::uint32_t attempt) override { ++radioStops; observation={}; observation.attempt=attempt; online=false; return true; }
    bool start(const WifiProfile& profile,std::uint32_t attempt) override {
        ++radioStarts; CHECK(std::strcmp(profile.ssid,"observed-network")==0 && std::strcmp(profile.password,"a")==0);
        observation={}; observation.attempt=attempt; observation.phase=StationPhase::Online;
        observation.link=1; std::strcpy(observation.ssid,profile.ssid); online=true; return true;
    }
} radio;
struct Scanner : WifiScanPort {
    WifiScanSnapshot value{};
    bool start(std::uint32_t request,std::uint32_t,const WifiScanKnown&) override {
        ++scanStarts; value={}; value.request=request; value.phase=WifiScanPhase::Ready;
        value.count=value.total=1; std::strcpy(value.entries[0].ssid,"observed-network"); value.entries[0].rssi=-40; return true;
    }
    void cancel(std::uint32_t request) override { if(value.request==request) value.phase=WifiScanPhase::Cancelled; }
    WifiScanSnapshot observe(std::uint32_t) override { return value; }
} scanner;
struct NoCredentialsControl : ControlPort {
    bool submit(const ControlJob&) override { CHECK(false); return false; }
    bool poll(ControlResult&) override { return false; }
} control;
namespace csos {
StorageDiagnostic storageDiagnostic(){return {};}
DeviceResourceSnapshot deviceResources(bool detailed){
    if(detailed) {
        CHECK(diagnosticMode && (diagnosticKind==DiagnosticDocumentKind::Diagnostics || diagnosticKind==DiagnosticDocumentKind::Measures));
        ++diagnosticResourceCalls;
    }
    DeviceResourceSnapshot out;out.available=out.detailedAvailable=true;out.cpuPercent=42;
    out.freeInternalBytes=65536;out.minimumInternalBytes=32768;out.largestInternalBytes=16384;return out;
}
bool startDesktopAudio(DesktopRecordContext,DesktopOutboxToken,std::uint8_t,std::uint8_t,std::uint8_t){CHECK(false);return false;}
DesktopAudioSnapshot desktopAudioSnapshot(DesktopOutboxToken){return {};}
bool requestDesktopAudio(DesktopOutboxToken,DesktopAudioCommand,int){CHECK(false);return false;}
bool requestDesktopAudioStop(DesktopOutboxToken){return true;}
DeviceSettingsStore& deviceSettingsStorage(){return deviceStore;}
CalibrationStore& calibrationStorage(){return calibrationStore;}
bool initializeDesktopSessionWorker(){return true;}
void observeDesktopSession(SessionToken,bool,std::uint32_t){}
DesktopSessionSnapshot desktopSessionSnapshot(){return {};}
bool submitDesktopSession(const DesktopSessionJob&){CHECK(false);return false;}
bool startDesktopPresentation(const PresentationJob&){CHECK(false);return false;}
PresentationSnapshot desktopPresentationSnapshot(SessionToken){return {};}
bool configureDesktopPresentation(SessionToken,PresentationOptions){CHECK(false);return false;}
bool stopDesktopPresentation(SessionToken){CHECK(false);return false;}
bool desktopSessionCurrent(SessionToken){return false;}
bool requestDesktopClose(SessionToken){CHECK(false);return false;}
bool finishDesktopClose(SessionToken){CHECK(false);return false;}
bool acknowledgeDesktopRelease(SessionToken){CHECK(false);return false;}
DesktopOutboxResult queueDesktopCommand(DesktopOutboxToken,std::uint8_t,const std::uint8_t*,std::size_t,std::uint32_t){CHECK(false);return DesktopOutboxResult::Fault;}
bool takeDesktopRecord(DesktopReceivedRecord&){CHECK(false);return false;}
const std::uint8_t* desktopImageBytes(const DesktopImageLease&,std::size_t&){CHECK(false);return nullptr;}
bool releaseDesktopImage(const DesktopImageLease&){CHECK(false);return false;}
static unsigned preDesktopHudWrites;
bool presentBoardHudStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count){
    CHECK(top<113 && rows && rows<=6 && top+rows<=113 && pixels && count==240*rows);
    ++preDesktopHudWrites;return true;
}
bool presentBoardHudStatusStrip(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count){
    CHECK(top>=113 && top+rows<=135 && rows && rows<=6 && pixels && count==240*rows);return true;
}
int boardBatteryLevel(){return 75;}
ExternalDisplay& externalDisplay() { return display; }
WifiSettingsStore& wifiSettingsStorage() { return wifiStore; }
AccessSettingsStore& accessSettingsStorage() { return accessStore; }
BlobResult loadInitialAccessSettings(AccessSettings& out) { return accessStore.load(out); }
bool initializeWifiStation() { return true; }
StationPort& wifiStation() { return radio; }
WifiScanPort& wifiScan() { return scanner; }
StationObservation wifiStationObservation() { return radio.observation; }
void nativeDesktopProbe(const ControlJob&,ControlResult&) { CHECK(false); }
bool initializeControlWorker(ControlProbe probe) { CHECK(probe==nativeDesktopProbe); ++workerStarts; return true; }
ControlPort& nativeControlPort() { return control; }
void observeControlContext(std::uint32_t,const StationObservation&) {}
BoardFault boardFault() { return BoardFault::None; }
bool setBoardBrightness(std::uint8_t value){CHECK(value==140);return true;}
void showBoardStatus(const char*,const char*) { ++boardMessages; }
KeypadSample pollBoard() {
    struct Step { unsigned at,column,row; bool down; };
    if(deviceRecoveryMode) {
        static const Step steps[]={{300,0,1,true},{303,0,1,false},{500,13,2,true},{503,13,2,false},
            {700,0,1,true},{703,0,1,false},{900,13,2,true},{903,13,2,false},{1100,13,2,true},{1103,13,2,false},
            {1300,10,3,true},{1303,10,3,false},{1306,13,2,true},{1309,13,2,false},{1600,13,2,true},{1603,13,2,false},
            {1606,13,2,true},{1609,13,2,false},{1900,13,2,true},{1903,13,2,false},{2100,0,0,true},{2103,0,0,false}};
        static unsigned index=0;
        if(index<22 && now>=steps[index].at) {
            if(index>=14 && (!deviceRecoverySeen || now<deviceRecoveryShownAt+60))return {KeypadKind::Empty};
            if(index>=18 && deviceRecoveryRetry && (!deviceRecoveryFailureSeen || now<deviceRecoveryFailureAt+60))return {KeypadKind::Empty};
            auto step=steps[index++];
            if(index==14)CHECK(!deviceMemory.writes);
            if(deviceRecoveryCancel && index>=15 && index<=16){step.column=1;step.row=3;}
            if(!deviceRecoveryRetry && index>=17 && index<=20)return {KeypadKind::Empty};
            return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    if(wifiRecoveryMode) {
        static const Step steps[]={{300,13,2,true},{303,13,2,false},{600,13,2,true},{603,13,2,false},
            {900,2,2,true},{903,2,2,false},{1200,13,2,true},{1203,13,2,false},
            {1206,13,2,true},{1209,13,2,false},{1500,13,2,true},{1503,13,2,false}};
        static unsigned index=0;
        if(index<12 && now>=steps[index].at) {
            if(index>=10 && (!wifiRecoverySeen || now<wifiRecoveryShownAt+60))return {KeypadKind::Empty};
            const auto step=steps[index++];
            if(index==10)CHECK(!radioStarts && !wifiMemory.writes);
            return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    if(accessRecoveryMode) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out;unsigned at=300;
            const auto press=[&](unsigned column,unsigned row){out.push_back({at,column,row,true});out.push_back({at+3,column,row,false});at+=200;};
            press(0,1);press(13,2);press(13,2);for(unsigned n=0;n<3;++n)press(0,1);
            press(13,2);press(2,2);press(13,2);press(13,2);
            // Same old confirmation still displayed: this must not replace data.
            out.push_back({at-194,13,2,true});out.push_back({at-191,13,2,false});
            press(13,2);return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at) {
            if(index>=steps.size()-2 && (!accessRecoverySeen || now<accessRecoveryShownAt+60))return {KeypadKind::Empty};
            const auto step=steps[index++];
            if(index==steps.size()-2)CHECK(!accessMemory.writes);
            return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    if(diagnosticMode) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out;unsigned at=300;
            const auto press=[&](unsigned col,unsigned row){out.push_back({at,col,row,true});out.push_back({at+3,col,row,false});at+=200;};
            press(0,1);press(13,2);for(unsigned n=0;n<4;++n)press(0,1);press(13,2);
            const unsigned selection=diagnosticKind==DiagnosticDocumentKind::Diagnostics?1:diagnosticKind==DiagnosticDocumentKind::Events?2:diagnosticKind==DiagnosticDocumentKind::Measures?3:4;
            for(unsigned n=0;n<selection;++n)press(0,1);
            press(13,2);press(11,3);press(13,2);press(0,0);press(13,2);press(1,3);return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at){const auto step=steps[index++];return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};}
        return {KeypadKind::Empty};
    }
    if(guideMode) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out;unsigned at=300;
            const auto press=[&](unsigned column,unsigned row){out.push_back({at,column,row,true});out.push_back({at+3,column,row,false});at+=200;};
            press(0,1);press(13,2);for(unsigned n=0;n<4;++n)press(0,1);
            press(13,2);press(13,2);press(11,3);press(13,2);press(0,0);press(13,2);press(1,3);return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at){
            if(guideTouchMode && index>=18 && !guideNextSeen)return {KeypadKind::Empty};
            const auto step=steps[index++];
            if(guideTouchMode && step.column==11 && step.row==3)return {KeypadKind::Empty};
            return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    if(menuTouchMode)return {KeypadKind::Empty};
    if(touchMode) {
        static const Step typing[]={{60,2,2,true},{63,2,2,false},{300,13,2,true},{303,13,2,false}};
        static unsigned index=0;
        if(passwordShownAt && index<4 && now>=passwordShownAt+typing[index].at) {
            const auto step=typing[index++];return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.column),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    static const Step steps[]{
        {300,13,2,true},{303,13,2,false}, // Home Enter -> scan
        {600,13,2,true},{603,13,2,false}, // detected secure network -> password
        {900,1,3,true},{903,1,3,false},   // Opt -> list
        {1100,1,3,true},{1103,1,3,false}, // Opt -> Home; no trailing menu reopen
        {1400,13,2,true},{1403,13,2,false},
        {1700,13,2,true},{1703,13,2,false},
        {1900,2,2,true},{1903,2,2,false}, // A
        {2200,13,2,true},{2203,13,2,false},
    };
    static unsigned index=0;
    if(index<sizeof steps/sizeof *steps && now>=steps[index].at) {
        const auto step=steps[index++]; return {step.down?KeypadKind::Pressed:KeypadKind::Released,
            static_cast<std::uint8_t>(step.column),static_cast<std::uint8_t>(step.row)};
    }
    return {KeypadKind::Empty};
}
}
std::int64_t esp_timer_get_time() { return std::int64_t(now)*1000; }
void* heap_caps_malloc(std::size_t,unsigned){CHECK(false);return nullptr;}
void* heap_caps_aligned_alloc(std::size_t,std::size_t,unsigned){CHECK(false);return nullptr;}
void heap_caps_free(void*){CHECK(false);}
void vTaskDelay(TickType_t delay) {
    now+=delay;
    if(now==1302 && !touchMode && !menuTouchMode && !guideMode && !diagnosticMode && !accessRecoveryMode && !wifiRecoveryMode && !deviceRecoveryMode) {
        HomeState home; const auto view=homeView(home,now,"",HomeFocus::Primary); LocalRasterizer renderer;
        std::vector<std::uint8_t> expected(320*240*2);
        for(unsigned row=0;row<240;row+=6) CHECK(renderer.render(view,row,6,expected.data()+row*640,3840));
        CHECK(panel.complete==expected && radioStarts==0 && wifiMemory.writes==0);
    }
    if(now>=(menuTouchMode?6000u:diagnosticMode?6000u:guideMode?4000u:3000u)) throw Finished{};
}
int main(int argc,char** argv) {
    const char* diagnosticNames[]{"diagnostics","measures","events","info"};
    for(unsigned n=0;n<4;++n)if(argc==2 && std::strcmp(argv[1],diagnosticNames[n])==0){diagnosticMode=true;diagnosticKind=static_cast<DiagnosticDocumentKind>(n);}
    deviceRecoveryCancel=argc==2 && std::strcmp(argv[1],"device-recovery-cancel")==0;
    deviceRecoveryRetry=argc==2 && std::strcmp(argv[1],"device-recovery-retry")==0;
    deviceRecoveryMode=deviceRecoveryCancel || deviceRecoveryRetry || (argc==2 && std::strcmp(argv[1],"device-recovery")==0);
    if(deviceRecoveryMode){deviceMemory.saved={1};deviceMemory.failFirstCommit=deviceRecoveryRetry;}
    wifiRecoveryMode=argc==2 && std::strcmp(argv[1],"wifi-recovery")==0;
    if(wifiRecoveryMode)wifiMemory.saved={1};
    accessRecoveryMode=argc==2 && std::strcmp(argv[1],"access-recovery")==0;
    if(accessRecoveryMode)accessMemory.saved={1};
    touchMode=argc==2 && std::strcmp(argv[1],"touch")==0;
    guideTouchMode=argc==2 && std::strcmp(argv[1],"guide-touch")==0;
    guideMode=guideTouchMode || (argc==2 && std::strcmp(argv[1],"guide")==0);
    menuTouchMode=argc==2 && std::strcmp(argv[1],"menu-touch")==0;
    if(touchMode || menuTouchMode || guideTouchMode)CHECK(calibrationStore.saveAccepted({320,240,1},{.1,0,0,0,.1,0})==BlobResult::Ok);
    try { runApplication(); CHECK(false); } catch(const Finished&) {}
    if(deviceRecoveryMode) {
        CHECK(deviceRecoverySeen && deviceRecoveryShownAt && menuBrightness==std::vector<unsigned>({255,230}));
        CHECK(!wifiMemory.writes && !accessMemory.writes && !calibrationMemory.writes && !scanStarts && !radioStarts);
        if(deviceRecoveryCancel)CHECK(deviceMemory.saved==std::vector<std::uint8_t>{1} && !deviceMemory.writes);
        else {DeviceSettings loaded;CHECK(deviceStore.load(loaded)==BlobResult::Ok && loaded.hudBrightness==10 && loaded.tftBrightness==9 && loaded.quality==1 && loaded.fpsCap==4);
            CHECK(deviceMemory.writes==(deviceRecoveryRetry?2u:1u));if(deviceRecoveryRetry)CHECK(deviceRecoveryFailureSeen);}
        std::puts("PASS actual pre-Linux device preference recovery: shown applied values, current confirmation/cancel/retry and only device archive");return 0;
    }
    if(wifiRecoveryMode) {
        WifiProfiles loaded;CHECK(wifiRecoverySeen && wifiRecoveryShownAt && wifiMemory.writes==1 && wifiStore.load(loaded)==BlobResult::Ok);
        CHECK(loaded.find("observed-network")==0 && std::strcmp(loaded.items[0].password,"a")==0 && online);
        CHECK(scanStarts==1 && radioStarts==1 && radioStops==1 && !accessMemory.writes && !deviceMemory.writes && !calibrationMemory.writes);
        std::puts("PASS actual pre-Linux Wi-Fi recovery: scanned candidate/password, completed warning, verified network and only scoped profile replacement");return 0;
    }
    if(accessRecoveryMode) {
        AccessSettings loaded;CHECK(accessRecoverySeen && accessRecoveryShownAt && accessMemory.writes==1 && accessStore.load(loaded)==BlobResult::Ok);
        CHECK(std::strcmp(loaded.desktopPin,"a")==0 && !loaded.githubToken[0] && !loaded.servicePassword[0]);
        CHECK(!wifiMemory.writes && !deviceMemory.writes && !calibrationMemory.writes && !scanStarts && !radioStarts);
        CHECK(workerStarts==1 && !online);
        std::puts("PASS actual pre-Linux access recovery: edited candidate, completed TFT warning, separate confirmation and only verified access replacement");return 0;
    }
    if(diagnosticMode) {
        CHECK(diagnosticSeen && diagnosticNextSeen && workerStarts==1);
        CHECK(bool(diagnosticResourceCalls)==(diagnosticKind==DiagnosticDocumentKind::Diagnostics || diagnosticKind==DiagnosticDocumentKind::Measures));
        CHECK(!scanStarts && !radioStarts && !wifiMemory.writes && !accessMemory.writes && !deviceMemory.writes);
        std::puts("PASS actual pre-Linux source document: facts/phase/resource ownership, pages/back/reopen/Opt and no Start or writes");return 0;
    }
    if(guideMode) {
        CHECK(guideSeen && guideSeenAt && guideNextSeen && guideHomeSeen && workerStarts==1);
        CHECK(!scanStarts && !radioStarts && !wifiMemory.writes && !accessMemory.writes && !deviceMemory.writes);
        std::puts("PASS actual pre-Linux Guide/read/topic/part/back/reopen/Opt/Home on TFT without network or writes");return 0;
    }
    if(menuTouchMode) {
        if(!menuDone)std::fprintf(stderr,"menu replay stalled: stage=%u shownAt=%u lightWrites=%u changes=%u\n",menuStep,menuShownAt,deviceMemory.writes,unsigned(menuBrightness.size()));
        CHECK(menuDone && workerStarts==1 && !scanStarts && !radioStarts && !wifiMemory.writes && !accessMemory.writes);
        DeviceSettings loaded;CHECK(deviceStore.load(loaded)==BlobResult::Ok && loaded.tftBrightness==9);
        CHECK(deviceMemory.writes==1 && menuBrightness==std::vector<unsigned>({255,230}));
        std::puts("PASS actual calibrated TFT Manage/Screens/light/decrease/verified save/back/Home without keyboard or Linux");return 0;
    }
    if(touchMode)CHECK(pickerShownAt && passwordShownAt);
    CHECK(workerStarts==1 && scanStarts==(touchMode?1u:2u) && radioStarts==1 && radioStops==1 && online);
    CHECK(wifiMemory.writes==1 && accessMemory.writes==0 && boardMessages==1);
    CHECK(preDesktopHudWrites>0);
    WifiProfiles saved; CHECK(wifiStore.load(saved)==BlobResult::Ok && saved.find("observed-network")>=0);
    std::puts("Native application composition: Home/TFT network/password/cancel/test/save path passed (real loop/renderers; simulated board/SDK ports).");
}
