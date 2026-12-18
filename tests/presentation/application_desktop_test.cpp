#include "csos/access_storage.hpp"
#include "csos/board.hpp"
#include "csos/control_worker.hpp"
#include "csos/desktop_probe.hpp"
#include "csos/desktop_session.hpp"
#include "csos/desktop_presentation.hpp"
#include "desktop_presentation_owner.hpp"
#include "csos/desktop_audio.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/device_storage.hpp"
#include "csos/device_resources.hpp"
#include "csos/storage_diagnostic.hpp"
#include "csos/calibration_storage.hpp"
#include "csos/external_devices.hpp"
#include "csos/local_renderer.hpp"
#include "csos/diagnostic_document.hpp"
#include "csos/ui_automation_device.hpp"
#include "csos/wifi_station.hpp"
#include "csos/wifi_storage.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_CSOS_BLE_TRIAL
#include "csos/ble_trial_device.hpp"
#endif
#include "csos/media_telemetry.hpp"
#include "csos/media_telemetry_hooks.hpp"
#if CONFIG_CSOS_FPS_PROBE || CONFIG_CSOS_FRAME_TRACE || CONFIG_CSOS_UI_TRACE || CONFIG_CSOS_INPUT_TELEMETRY
#include "esp_app_trace.h"
#endif
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <vector>
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"FAIL %u line%d: %s\n",now,__LINE__,#x);std::exit(1);} } while(false)
using namespace csos;
void runApplication();
#if CONFIG_CSOS_USB_HEALTH
void beginUsbHealthReplay();
void checkUsbHealthReplay(bool required,bool quarantined);
#endif
static std::uint32_t now;
static bool cancelTest,quarantineTest,stopTest,staleTest,noMemoryTest,linkLossTest,leaseTest,scrollTest,essentialTest,dmaTest,submitted,barrier,acknowledged,closing,heldLease;
static unsigned heldAt,dmaPolls,presentationStarts;
static bool failureNotice,quarantineNotice;
static bool submitTest,authTest,submitRejected;
static bool authenticationNotice;
static bool idleTest,idleStatusSeen;
static bool hudFeedbackTest,feedbackFnSeen,feedbackPreciseSeen,feedbackTypingQuiet;
static unsigned feedbackBaseAt,feedbackFnAt,feedbackControlAt,feedbackCaseAt,feedbackWritesAtTyping;
static std::array<std::uint16_t,240*22> retainedStatusPixels{};
static bool preferencesTest,saveFailureTest,saveFailureNotice;
static bool audioPreferencesTest,audioPreferencesFailure;
static bool bleTrialTest=false;
#if CONFIG_CSOS_BLE_TRIAL
static bool bleTrialRefused=false,bleTrialReleased=false;
static csos::BleTrialStatus bleTrialStatus;
static csos::SessionToken bleTrialSession{};
static std::vector<csos::BleTrialCommand> bleTrialCommands;
namespace csos {
bool requestBleTrialDevice(BleTrialCommand command,SessionToken session) {
    CHECK(session.context==bleTrialSession.context && session.attempt==bleTrialSession.attempt);
    bleTrialCommands.push_back(command);
    if(command==BleTrialCommand::Start)bleTrialStatus.phase=bleTrialRefused?BleTrialPhase::StartFailed:BleTrialPhase::On;
    if(command==BleTrialCommand::Scan)bleTrialStatus.phase=BleTrialPhase::Scanning;
    if(command==BleTrialCommand::Stop)bleTrialStatus.phase=BleTrialPhase::Off;
    return !bleTrialRefused;
}
void serviceBleTrialDevice(SessionToken session,bool ready) {
    bleTrialSession=session;
    if(!ready && bleTrialStatus.phase!=BleTrialPhase::Off) {
        bleTrialReleased=true;bleTrialStatus.phase=BleTrialPhase::Off;
    }
}
BleTrialStatus bleTrialDeviceStatus() {return bleTrialStatus;}
}
#endif
static bool deviceRecoveryTest,deviceRecoveryCancel,deviceRecoveryHudSeen,deviceRecoveryMenuSeen;
static bool deviceRecoveryRelease,deviceRecoveryHomeSeen;
static std::vector<std::uint8_t> recoveryReturnPixels;
static unsigned deviceRecoveryHudAt,deviceRecoveryQualityCommands;
static std::array<std::uint16_t,240*113> deviceRecoveryHudPixels{};
static bool saveFooterSeen,saveFooterDifferent,uncertainSaveTest;
static bool oldQualityFrameTest;
static bool lightsTest,lightSaveFailureTest,lightPwmFailureTest,lightPwmFailed,typedWhileDark,ackWhileDark;
static unsigned blankAt;
static bool lightFrameSeen;
static bool offlineLightFailureTest,lightFailureNotice;
static bool losslessTest,prematureLosslessTest,losslessRequestFailureTest,jpegOnlyTest,losslessPresented;
static unsigned losslessRequests;
static bool mediaTest,mediaStartFailureTest,mediaHostFailureTest;
static unsigned mediaStarts,mediaStops,mediaStartedAt,mediaCommands,mediaReleaseAt;
static DesktopAudioSnapshot audioState{};
static bool microphoneTraceTest,traceOnFrameSeen,traceOffFrameSeen;
static std::array<std::uint16_t,240*135> audioHudPixels{};
static bool audioFrameSaved=false;
static std::vector<unsigned> tftLights,hudLights;
static unsigned preferenceCommands;
static unsigned attempts,closedAttempts,recordIndex;
static bool essentialFailed,secondTyping;
static std::array<std::uint16_t,240*21> initialRow{},scrolledRow{};
static bool initialRowSeen,scrolledRowSeen;
static unsigned attemptAcksAtStart;
static unsigned releaseAttempts;
static unsigned startupSettings;
static unsigned allocationCalls,staleSnapshots;
static unsigned stopRequests,postCloseStatus;
static unsigned started,atConnect,ackCount,releasedLeases,hudWrites,desktopTransfers,localTransfersAfterRelease,liveAllocations;
static const std::uint8_t* localTftBand=nullptr;
static const std::uint8_t* borrowedPresentationBand=nullptr;
#if CONFIG_CSOS_INPUT_TELEMETRY
static unsigned inputKeyRows,inputSessionRows,inputStatusRows,inputClickRows;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<320);
    const std::string line(static_cast<const char*>(bytes),size);
    CHECK(line.find("fixture-pass")==std::string::npos && line.find("fixture-only")==std::string::npos);
    if(line.find("[CSOS] status ")==0){CHECK(now>=10000);++inputStatusRows;}
    else {
        CHECK(submitted && !acknowledged && !closing);
        if(line.find("[CSOS] keypad_change=")==0){CHECK(line.find("pressed_count=")!=std::string::npos);++inputKeyRows;}
        else if(line.find("[CSOS] session ")==0)++inputSessionRows;
        else if(line.find("[CSOS] direct_click ")==0)++inputClickRows;
        else CHECK(line.find("[CSOS] input ")==0 && line.find("tca_pending=unknown")!=std::string::npos);
    }
    return -1; // Every diagnostic refusal leaves image/input/cleanup unchanged.
}
std::size_t heap_caps_get_free_size(unsigned caps){CHECK(caps==3);return 147456;}
std::size_t heap_caps_get_minimum_free_size(unsigned caps){CHECK(caps==3);return 100000;}
std::size_t heap_caps_get_largest_free_block(unsigned caps){CHECK(caps==3);return 65536;}
namespace csos {
std::array<int,2> boardKeyboardPins(){return {8,9};}
KeypadFault keyboardFault(){return KeypadFault::None;}
}
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
static MediaTelemetry applicationMedia;
static unsigned mediaJpegCalls,mediaDmaCalls;
static unsigned mediaSaveCalls;
namespace csos {
std::uint32_t mediaNow(){return now*1000u;}
void mediaDraw(std::uint32_t us){CHECK(submitted && !acknowledged && !closing);applicationMedia.draw(us);}
void mediaFrame(){CHECK(submitted && !acknowledged && !closing);applicationMedia.frame();}
void mediaJpeg(std::uint32_t us){++mediaJpegCalls;applicationMedia.jpeg(us);}
void mediaJpegBackend(bool block){CHECK(!block);applicationMedia.jpegBackend(block);}
void mediaDmaWait(std::uint32_t us){++mediaDmaCalls;applicationMedia.dmaWait(us);}
void mediaPixelCallback(std::uint32_t us){applicationMedia.pixelCallback(us);}
void mediaTransfer(std::uint32_t us,bool completed){applicationMedia.transfer(us,completed);}
void mediaFrameQuality(unsigned quality){applicationMedia.frameQuality(quality);}
void mediaFrameIdentity(std::uint32_t session,std::uint32_t frame){applicationMedia.frameIdentity(session,frame);}
void mediaSettingsSave(std::uint32_t us,unsigned result){++mediaSaveCalls;applicationMedia.settingsSave(us,result);}
}
#endif
#if CONFIG_CSOS_UI_TRACE
static unsigned uiChanges,uiCycles,uiFirstChange,uiLastCycle,uiLastChange,uiBoundaries;
static bool uiRejected;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout) {
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<112 && submitted && !acknowledged && !closing);
    const std::string line(static_cast<const char*>(bytes),size);
    char step[32]{};unsigned focus,page,item,at;int consumed=0;
    CHECK(std::sscanf(line.c_str(),"[CSOS] ui_step=%31s focus=%u page=%u item=%u ms=%u\n%n",step,&focus,&page,&item,&at,&consumed)==5);
    CHECK(unsigned(consumed)==size && at==now && focus<=6 && page<256 && item<256);
    static const char* names[]{"input_changed","cycle","rx_begin","rx_end","input_begin","input_end","touch_begin","touch_end","hud_begin","hud_end","status_begin","status_end"};
    CHECK(std::any_of(std::begin(names),std::end(names),[&](const char* name){return std::strcmp(step,name)==0;}));
    if(std::strcmp(step,"input_changed")==0){if(!uiChanges)uiFirstChange=now;++uiChanges;uiLastChange=now;}
    if(std::strcmp(step,"cycle")==0){CHECK(uiChanges && now-uiLastChange<5000 && (!uiLastCycle || now-uiLastCycle>=500));++uiCycles;uiLastCycle=now;}
    ++uiBoundaries;if(!uiRejected){uiRejected=true;return -1;}return ESP_OK;
}
#endif
#if CONFIG_CSOS_FRAME_TRACE
static unsigned traceFrames,traceDumps,traceRows;
static std::uint32_t traceTileAt;
static bool traceRefused;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout) {
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<128);
    CHECK(acknowledged && !liveAllocations && !heldLease);
    const std::string line(static_cast<const char*>(bytes),size);
    if(line=="[CXL-DIAG BEGIN v1]\n"){++traceDumps;traceRows=0;}
    else if(line.find("[CXL-DIAG END ")==0) {
        unsigned rows,crc,complete;CHECK(std::sscanf(line.c_str(),"[CXL-DIAG END count=%u crc32=%x complete=%u]",&rows,&crc,&complete)==3);
        CHECK(rows==traceRows && !complete); // Refused frame_stats must mark the dump incomplete.
    }else {
        ++traceRows;
        if(line.find("frame_stats,")==0) {
            unsigned total;CHECK(std::sscanf(line.c_str(),"frame_stats,%u",&total)==1 && total==traceFrames);
            traceRefused=true;return -1; // Remains a diagnostic refusal, never a desktop fault.
        }
    }
    return ESP_OK;
}
#endif
#if CONFIG_CSOS_FPS_PROBE
static unsigned probeSelects,probeSamples,probeExits,probeRefusals,probeQueuedCaps;
static unsigned probeLastAt,probeLastTotal,probeCap=255;
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout) {
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<224);
    const std::string line(static_cast<const char*>(bytes),size);
    char event[16]{};unsigned at,sequence,cap,selected,elapsed,frames,total;
    CHECK(std::sscanf(line.c_str(),"[CSOS] fps_probe event=%15s ms=%u seq=%u cap=%u selected_ms=%u dt_ms=%u frames=%u total=%u",
        event,&at,&sequence,&cap,&selected,&elapsed,&frames,&total)==8);
    CHECK(at==now && cap==probeCap && total==ackCount);
    if(std::strcmp(event,"select")==0) {
        CHECK(!barrier && selected==now && !elapsed && !frames);
        CHECK(sequence==++probeSelects);probeLastAt=now;probeLastTotal=total;
    }else {
        CHECK(sequence==probeSelects && elapsed==now-probeLastAt && frames==total-probeLastTotal);
        if(std::strcmp(event,"sample")==0) {
            CHECK(ackCount && !closing && elapsed>=1000);
            if(!probeRefusals++){return -1;}
            ++probeSamples;
        }else {
            CHECK(std::strcmp(event,"exit")==0 && acknowledged && !liveAllocations && !heldLease);
            ++probeExits;
        }
        probeLastAt=now;probeLastTotal=total;
    }
    return ESP_OK;
}
#endif
static std::vector<std::uint8_t> jpeg;
static std::vector<std::uint8_t> lossless;
static DesktopSessionSnapshot worker;
static DesktopSessionJob copied;
static SessionToken observed;
static bool inputSeen,inputReleased;
static DesktopUplink uplink{{0x12345678,63}};
static bool touchTest,touchDeclinedTest,touchFaultTest,touchFaultSeen;
static bool touchDelayedTest;
static bool touchCancelTest;
static bool guideTest,guideHudSeen,guideHudNextSeen,guideHudReopened;
static bool diagnosticTest,diagnosticHudSeen,diagnosticHudNextSeen,diagnosticControlFailure;
static DiagnosticDocumentKind diagnosticKind;
static unsigned diagnosticResourceCalls,diagnosticLocalAt,diagnosticRemoteAt;
static std::array<std::uint16_t,240*113> diagnosticPixels{};
static std::array<std::uint16_t,240*113> guideHudPixels{};
static unsigned desktopTouchReads;
static std::vector<std::vector<std::uint8_t>> touchClicks;
struct Finished{};
static bool calibrationSkipTest,calibrationSaveTest,calibrationOfferSeen,calibrationSkipSeen,calibrationReviewSeen,calibrationHomeSeen;
static bool calibrationRecoveryTest,calibrationWarningSeen;
static bool calibrationRepeatTest,calibrationMenuTest,calibrationDiscarded;
static bool calibrationLinkTest;
static unsigned calibrationRounds;
static bool calibrationTargetActive,calibrationFirstSubmit,calibrationDone;
static UiAutomationSnapshot completedLocalFrame;
static unsigned calibrationIndex,calibrationReads,calibrationReleases,calibrationReadAt;
static bool calibrationTest() { return calibrationSkipTest || calibrationSaveTest || calibrationRepeatTest || calibrationMenuTest || calibrationLinkTest; }
static void calibrationFrame(const std::vector<std::uint8_t>&);
static RawTouch calibrationRaw();
struct Panel final : DisplayPort {
    bool pending=false;const std::uint8_t* retained=nullptr;std::vector<std::uint8_t> bytes;
    PixelRegion retainedRegion{};
    std::array<bool,240> restoredAfterDesktop{};
    std::vector<std::uint8_t> calibrationPixels;bool calibrationWhole=false;
    bool initialize() override {return true;}
    bool beginImage(PixelRegion) override {CHECK(!pending);return true;}
    void endImage() override {CHECK(!pending);}
    bool setBrightness(std::uint8_t value) override {
        tftLights.push_back(value);
        if(lightsTest && now>2000 && lightPwmFailureTest && !lightPwmFailed){lightPwmFailed=true;return false;}
        if(lightsTest && !value && !blankAt)blankAt=now;
        return true;
    }
    bool submit(PixelRegion r,const std::uint8_t* data,std::size_t size) override {
        CHECK(!pending && data && size==std::size_t(r.width)*r.height*2);
        CHECK(r.x>=0 && r.y>=0 && r.width<=320 && r.height<=16 && r.y+r.height<=240);
        if(!submitted || acknowledged)localTftBand=data;
        if(submitted && !acknowledged && r.width==32)++desktopTransfers; // Fixture video ROI, independent of local draw-buffer height.
        if(acknowledged)++localTransfersAfterRelease;
        if(hudWrites && !closing && worker.phase==DesktopWorkerPhase::Streaming)CHECK(r.width==32); // HUD menus cannot overwrite TFT Linux.
        if(losslessTest && recordIndex>=3 && r.width==32 && r.height==16) {
            for(std::size_t i=0;i<size;i+=2)CHECK(data[i]==7 && data[i+1]==0xe0);
            losslessPresented=true;
        }
        if(dmaTest && r.width==32 && !heldAt)heldAt=now;
        if(calibrationTest()) {
            CHECK(r.width==320 && r.height>0 && r.height<=16 && !submitted);
            calibrationPixels.resize(320*240*2);
            std::copy_n(data,size,calibrationPixels.data()+r.y*640);
            calibrationWhole=true;
        }
        retainedRegion=r;retained=data;bytes.assign(data,data+size);pending=true;return true;
    }
    bool waitCompletion() override {
        if(completed())return true;
        vTaskDelay(1); // Advance the controlled clock while the simulated DMA is held.
        return completed();
    }
    bool completed() override {
        CHECK(pending && std::equal(bytes.begin(),bytes.end(),retained));
        if(dmaTest && heldAt && now-heldAt<2200) {++dmaPolls;return false;}
        pending=false;retained=nullptr;
        if(acknowledged && retainedRegion.width==320)
            for(int y=retainedRegion.y;y<retainedRegion.y+retainedRegion.height;++y)restoredAfterDesktop[y]=true;
        if(calibrationWhole) {calibrationWhole=false;calibrationFrame(calibrationPixels);}
        if(deviceRecoveryRelease && acknowledged && retainedRegion.width==320) {
            // Model retained LCD pixels at their actual coordinates. Neither
            // transfer size nor a full redraw is part of the device contract.
            recoveryReturnPixels.resize(320*240*2);
            std::copy(bytes.begin(),bytes.end(),recoveryReturnPixels.begin()+retainedRegion.y*640);
            if(!deviceRecoveryHomeSeen) {
                HomeState home;const auto expected=homeView(home,0,"fixture-network",HomeFocus::Primary);
                LocalRasterizer renderer;std::vector<std::uint8_t> image(320*240*2);
                for(unsigned y=0;y<240;y+=6)CHECK(renderer.render(expected,y,6,image.data()+y*640,3840));
                // Host readiness can legitimately refresh during the frame;
                // the fully completed page must be Home, not the old recovery title.
                deviceRecoveryHomeSeen=std::equal(recoveryReturnPixels.begin(),recoveryReturnPixels.begin()+33*320*2,image.begin());
            }
        }
        return true;
    }
    bool readTouch(RawTouch& out) override {
        CHECK(!pending);
        if(touchCancelTest) {
            out=now>=800 && now<1000?RawTouch{true,1000,1900,300,true}:RawTouch{};return true;
        }
        if(touchTest && submitted && ackCount && !closing) {
            CHECK(!touchDeclinedTest);++desktopTouchReads;
            if(touchFaultTest && now>=900){touchFaultSeen=true;return false;}
            out={};
            if(now>=700 && now<1450)out={true,200,300,300,true};
            if(now>=1700 && now<2000)out={true,1200,900,300,true};
            if(now>=2100 && now<2450)out={true,std::uint16_t(now<2200?200:500),300,300,true};
            if(now>=2750 && now<3200)out={true,200,300,300,true}; // Held across Opt cancellation.
            if(now>=1900 && now<1940)out={true,5000,900,300,true}; // Invalid ADC is not a release.
            return true;
        }
        out=calibrationTest()?calibrationRaw():RawTouch{};return true;
    }
    bool close() override {CHECK(!pending);return true;}
} panel;
static ExternalDisplay display{panel};
struct Memory final : BlobPort {
    std::vector<std::uint8_t> saved,staged;unsigned writes=0,commits=0;bool failCommit=false,applyBeforeFailure=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=saved.size();if(!size)return BlobResult::Missing;CHECK(size<=capacity);std::copy(saved.begin(),saved.end(),out);return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {++writes;staged.assign(data,data+size);return BlobResult::Ok;}
    BlobResult commit() override {++commits;if(applyBeforeFailure)saved=staged;if(failCommit)return BlobResult::CommitFailed;saved=staged;return BlobResult::Ok;}
} wifiMemory,accessMemory,deviceMemory,calibrationMemory;
static WifiSettingsStore wifiStore{wifiMemory};static AccessSettingsStore accessStore{accessMemory};
static DeviceSettingsStore deviceStore{deviceMemory};
static CalibrationStore calibrationStore{calibrationMemory};
template<class View> static std::vector<std::uint8_t> calibrationPixels(const View& view) {
    LocalRasterizer renderer;std::vector<std::uint8_t> image(320*240*2);
    for(unsigned y=0;y<240;y+=6)CHECK(renderer.render(view,y,6,image.data()+y*640,3840));
    return image;
}
static CalibrationView expectedCalibrationTarget(unsigned n) {
    static constexpr CalibrationPoint targets[]={{16,16},{160,16},{303,16},{16,120},{160,120},{303,120},
        {16,223},{160,223},{303,223},{8,8},{160,8},{311,8},{311,120},{311,231},{160,231},{8,231},{8,120}};
    CalibrationView v;v.revision=1;v.offer=false;v.connectRequested=true;v.pen.run=1;
    v.restarted=calibrationRounds>0;
    if(n<17) {v.pen.stage=n<9?PenCalibrationStage::Fitting:PenCalibrationStage::Checking;v.pen.target=2;
        v.pen.position=n<9?n:n-9;v.pen.total=n<9?9:8;v.pen.crosshair=targets[n];}
    else {v.pen.stage=PenCalibrationStage::Review;v.pen.errors={8,0,0};}
    return v;
}
static void calibrationFrame(const std::vector<std::uint8_t>& pixels) {
    CalibrationView offer;offer.revision=1;offer.connectRequested=!calibrationMenuTest;
    static const auto initial=calibrationPixels(offer);
    if(pixels==initial) {CHECK(!calibrationFirstSubmit);calibrationOfferSeen=true;}
    offer.skipSelected=true;static const auto skip=calibrationPixels(offer);
    if(pixels==skip)calibrationSkipSeen=true;
    if(calibrationRecoveryTest && calibrationReviewSeen) {
        auto warning=expectedCalibrationTarget(17);warning.replaceDamaged=true;
        static const auto expectedWarning=calibrationPixels(warning);
        if(pixels==expectedWarning){if(!calibrationWarningSeen)CHECK(!calibrationMemory.writes);calibrationWarningSeen=true;}
    }
    if((calibrationSaveTest || calibrationRepeatTest || calibrationMenuTest) && !calibrationTargetActive && !calibrationDiscarded) {
        static unsigned expectedIndex=999;static std::vector<std::uint8_t> expected;
        if(expectedIndex!=calibrationIndex) {expectedIndex=calibrationIndex;expected=calibrationPixels(expectedCalibrationTarget(calibrationIndex));}
        if(pixels==expected) {
            if(calibrationIndex==17)calibrationReviewSeen=true;
            else {calibrationTargetActive=true;calibrationReads=calibrationReleases=0;}
        }
    }
    if(calibrationFirstSubmit || (calibrationMemory.writes && !calibrationMemory.saved.empty()) || (calibrationLinkTest && calibrationOfferSeen)) {
        static const auto ready=[] {
            HomeState home;home.network(true);home.observeHost(HostPhase::Running,1,home.context());home.observeDesktop(DesktopPhase::Ready,1,home.context());
            auto view=homeView(home,1,"fixture-network",calibrationMenuTest?HomeFocus::Manage:HomeFocus::Primary);
            std::strcpy(view.notice,calibrationMenuTest?"New calibration not saved":
                calibrationSaveTest?"Touch calibration saved":"Wi-Fi connected and saved");
            return calibrationPixels(view);
        }();
        if(pixels==ready)calibrationHomeSeen=true;
    }
}
static RawTouch calibrationRaw() {
    CHECK(now-calibrationReadAt>=20);calibrationReadAt=now;
    if(!calibrationTargetActive)return {};
    if(calibrationReads++<99) {
        const auto p=expectedCalibrationTarget(calibrationIndex).pen.crosshair;
        return {true,std::uint16_t(500+12*p.y),std::uint16_t(600+9*p.x),300,true};
    }
    if(++calibrationReleases==3) {calibrationTargetActive=false;++calibrationIndex;}
    return {};
}
static KeypadSample calibrationKey() {
    static bool initial=false,choice=false,confirm=false,save=false,connect=false,releasing=false;
    static unsigned releaseAt;static std::uint8_t column,row;
    if(releasing) {
        if(now<releaseAt)return {KeypadKind::Empty};
        releasing=false;return {KeypadKind::Released,column,row};
    }
    auto press=[&](unsigned col,unsigned line) {column=std::uint8_t(col);row=std::uint8_t(line);releasing=true;releaseAt=now+3;return KeypadSample{KeypadKind::Pressed,column,row};};
    if(calibrationMenuTest) {
        static unsigned step=0;
        if(step<13 && now>=400+step*200) {
            const auto current=step++;
            // Home Manage -> Tools/Screens -> the existing Calibrate row8.
            return current==1 || current==3 || current==12?press(13,2):press(0,1);
        }
        if(calibrationTargetActive && !calibrationDiscarded) {
            CHECK(!calibrationOfferSeen);calibrationDiscarded=true;calibrationTargetActive=false;return press(1,3);
        }
        if(calibrationOfferSeen && !choice && completedLocalFrame.type==8 && completedLocalFrame.page==0) {choice=true;return press(0,1);}
        if(calibrationSkipSeen && !confirm && completedLocalFrame.type==8 && completedLocalFrame.page==0 && completedLocalFrame.item==1) {confirm=true;return press(13,2);}
        if(calibrationHomeSeen) {calibrationDone=true;throw Finished{};}
        return {KeypadKind::Empty};
    }
    if(!initial && now>=400) {initial=true;return press(13,2);}
    const bool offerReady=completedLocalFrame.type==8 && completedLocalFrame.page==0;
    if(calibrationOfferSeen && !choice && offerReady) {choice=true;return calibrationSkipTest || calibrationLinkTest?press(0,1):press(13,2);}
    if((calibrationSkipTest || calibrationLinkTest) && calibrationSkipSeen && !confirm && offerReady && completedLocalFrame.item==1) {confirm=true;return press(13,2);}
    if(calibrationSaveTest && calibrationReviewSeen && !save && completedLocalFrame.type==8 && completedLocalFrame.page==4) {save=true;return press(13,2);}
    if(calibrationRecoveryTest && save) {
        static bool early=false,confirmed=false;
        if(!calibrationWarningSeen && !early) {early=true;CHECK(!calibrationMemory.writes);return press(13,2);}
        if(calibrationWarningSeen && !confirmed) {confirmed=true;CHECK(!calibrationMemory.writes);return press(13,2);}
    }
    if(calibrationRepeatTest && calibrationReviewSeen && completedLocalFrame.type==8 && completedLocalFrame.page==4) {
        if(!calibrationRounds) {
            ++calibrationRounds;calibrationIndex=0;calibrationReviewSeen=false;calibrationTargetActive=false;return press(4,1);
        }
        if(!calibrationDiscarded) {
            calibrationDiscarded=true;calibrationReviewSeen=calibrationOfferSeen=calibrationSkipSeen=false;return press(1,3);
        }
    }
    if(calibrationRepeatTest && calibrationDiscarded && calibrationOfferSeen && !save && offerReady) {save=true;return press(0,1);}
    if(calibrationRepeatTest && calibrationDiscarded && calibrationSkipSeen && !confirm && offerReady && completedLocalFrame.item==1) {confirm=true;return press(13,2);}
    if(calibrationHomeSeen && calibrationLinkTest) {calibrationDone=true;throw Finished{};}
    if(calibrationHomeSeen && !connect && completedLocalFrame.type==1 &&
       completedLocalFrame.page==unsigned(HomePhase::Ready) && completedLocalFrame.part==unsigned(HomeAction::ConnectDesktop)) {connect=true;return press(13,2);}
    return {KeypadKind::Empty};
}
struct Radio final : StationPort {
    StationObservation observation{};
    bool stop(std::uint32_t attempt) override {observation={};observation.attempt=attempt;return true;}
    bool start(const WifiProfile& p,std::uint32_t attempt) override {
        observation={};observation.attempt=attempt;observation.phase=StationPhase::Online;observation.link=1;
        std::strcpy(observation.ssid,p.ssid);return true;
    }
} radio;
struct Scanner final : WifiScanPort {
    WifiScanSnapshot snapshot{};
    bool start(std::uint32_t request,std::uint32_t,const WifiScanKnown&) override {
        CHECK(linkLossTest);snapshot={};snapshot.request=request;snapshot.phase=WifiScanPhase::Ready;return true;
    }
    void cancel(std::uint32_t) override {}
    WifiScanSnapshot observe(std::uint32_t) override {return snapshot;}
} scanner;
struct Control final : ControlPort {
    ControlJob job{};bool pending=false;
    bool submit(const ControlJob& value) override {
        CHECK(!submitted || acknowledged);
        if(value.operation==ControlOperation::Stop) {CHECK(barrier && acknowledged && postCloseStatus);++stopRequests;}
        else CHECK(value.operation==ControlOperation::Probe || value.operation==ControlOperation::Status);
        if(acknowledged && value.operation==ControlOperation::Status)++postCloseStatus;
        job=value;pending=true;return true;
    }
    bool poll(ControlResult& result) override {
        if(!pending)return false;
        result={};result.request=job.request;result.context=job.context;result.operation=job.operation;result.ok=true;result.host=HostPhase::Running;
        if(diagnosticTest && diagnosticKind==DiagnosticDocumentKind::Events && job.operation==ControlOperation::Status && !diagnosticControlFailure) {
            result.ok=false;result.http=403;result.fault=ControlFault::OperationFailed;diagnosticControlFailure=true;
        }
        pending=false;return true;
    }
} control;
static void pump() {
    if(!submitted || acknowledged)return;
    if(closing) {if(mediaStarts && barrier && now-mediaReleaseAt<200){worker.phase=DesktopWorkerPhase::Closing;return;}worker.phase=barrier?(quarantineTest?DesktopWorkerPhase::Quarantined:DesktopWorkerPhase::Released):DesktopWorkerPhase::Closing;return;}
    if(authTest && (!essentialTest || attempts==2) && now-atConnect>=120) {worker.phase=DesktopWorkerPhase::Closing;worker.fault=DesktopSessionFault::Authentication;return;}
    if(now-atConnect>=(touchCancelTest?1000u:200u))worker.phase=DesktopWorkerPhase::Streaming;
    else if(now-atConnect>=80)worker.phase=DesktopWorkerPhase::Authenticating;
}
namespace csos {
KeypadSample uiAutomationPoll(KeypadSample physical,std::uint32_t){return physical;}
bool uiAutomationPending(){return calibrationTest() || bleTrialTest;}
void uiAutomationObserve(const UiAutomationSnapshot& snapshot){completedLocalFrame=snapshot;}
StorageDiagnostic storageDiagnostic(){return {};}
DeviceResourceSnapshot deviceResources(bool detailed){
    CHECK(!detailed || (diagnosticTest && (diagnosticKind==DiagnosticDocumentKind::Diagnostics || diagnosticKind==DiagnosticDocumentKind::Measures)));
    if(detailed)++diagnosticResourceCalls;
    DeviceResourceSnapshot out;out.available=true;out.cpuPercent=42;out.detailedAvailable=detailed;
    out.freeInternalBytes=65536;out.minimumInternalBytes=32768;out.largestInternalBytes=16384;return out;
}
bool startDesktopAudio(DesktopRecordContext context,DesktopOutboxToken token,std::uint8_t volume,std::uint8_t micDb,std::uint8_t outputDb){
    CHECK(mediaTest && ackCount && context.session==0x12345678 && context.capabilities==59 && token.generation==7);
    CHECK(!mediaStarts++);mediaStartedAt=now;
    CHECK(volume==(audioPreferencesTest?7:5) && micDb==(audioPreferencesTest?3:0) && outputDb==(audioPreferencesTest?5:10));
    audioState.volume=volume;audioState.micDb=micDb;audioState.outputDb=outputDb;
    audioState.running=!mediaStartFailureTest;audioState.healthy=audioState.negotiated=!mediaStartFailureTest;
    audioState.playbackWanted=true;return !mediaStartFailureTest;
}
DesktopAudioSnapshot desktopAudioSnapshot(DesktopOutboxToken){if(mediaStarts)CHECK(!barrier);return audioState;}
bool requestDesktopAudioStop(DesktopOutboxToken){if(mediaStarts){++mediaStops;audioState.running=audioState.captureWanted=audioState.captureActive=false;}return true;}
bool requestDesktopAudio(DesktopOutboxToken token,DesktopAudioCommand command,int value){
    CHECK(mediaTest && mediaStarts && ackCount && token.generation==7 && !barrier);
    if(mediaStartFailureTest)return false;
    if(microphoneTraceTest && now>=3900 && now<4900)CHECK(command==DesktopAudioCommand::Trace);
    switch(command){
    case DesktopAudioCommand::Capture:CHECK(value==1);audioState.captureWanted=audioState.captureActive=!mediaHostFailureTest;if(mediaHostFailureTest)audioState.error=6;mediaCommands|=1;break;
    case DesktopAudioCommand::Playback:CHECK(value==0);audioState.playbackWanted=false;mediaCommands|=2;break;
    case DesktopAudioCommand::Volume:CHECK(value==1);++audioState.volume;mediaCommands|=4;break;
    case DesktopAudioCommand::MicGain:CHECK(value==1);++audioState.micDb;mediaCommands|=8;break;
    case DesktopAudioCommand::OutputGain:CHECK(value==1);++audioState.outputDb;mediaCommands|=16;break;
    case DesktopAudioCommand::Trace:
#if CONFIG_CSOS_MICROPHONE_TRACE
        CHECK(value==0 || value==1);
        audioState.traceWanted=audioState.traceActive=bool(value) && audioState.captureActive;
        mediaCommands|=value?32:64;
#else
        CHECK(false);
#endif
        break;
    }
    return true;
}
ExternalDisplay& externalDisplay(){return display;}
WifiSettingsStore& wifiSettingsStorage(){return wifiStore;}
AccessSettingsStore& accessSettingsStorage(){return accessStore;}
BlobResult loadInitialAccessSettings(AccessSettings& out){return accessStore.load(out);}
DeviceSettingsStore& deviceSettingsStorage(){return deviceStore;}
CalibrationStore& calibrationStorage(){return calibrationStore;}
bool initializeWifiStation(){return true;}
StationPort& wifiStation(){return radio;} WifiScanPort& wifiScan(){return scanner;}
StationObservation wifiStationObservation(){
    auto value=radio.observation;
    if(calibrationLinkTest && calibrationOfferSeen)value.link=2;
    if(linkLossTest && now>=1200){value.phase=StationPhase::Failed;value.link=2;}
    return value;
}
void nativeDesktopProbe(const ControlJob&,ControlResult&){CHECK(false);}
bool initializeControlWorker(ControlProbe p){CHECK(p==nativeDesktopProbe);return true;}
ControlPort& nativeControlPort(){return control;}
void observeControlContext(std::uint32_t,const StationObservation&){}
BoardFault boardFault(){return BoardFault::None;}
bool setBoardBrightness(std::uint8_t value){hudLights.push_back(value);return true;}
void showBoardStatus(const char* title,const char* detail){
    CHECK(title && detail);
    if(std::strcmp(title,"CS OS: desktop failed")==0)failureNotice=true;
    if(std::strcmp(title,"CS OS: desktop failed")==0 && std::strstr(detail,"authentication"))authenticationNotice=true;
    if(std::strcmp(title,"CS OS: cleanup incomplete")==0)quarantineNotice=true;
    if(std::strcmp(title,"CS OS: settings save failed")==0) {CHECK(!std::strstr(detail,"restart"));saveFailureNotice=true;}
    if(std::strstr(detail,"Display light control failed"))lightFailureNotice=true;
}
static void inspectPreferences(unsigned top,unsigned rows,const std::uint16_t* p,std::size_t count) {
    if(preferencesTest && now>=2700 && now<2780) {
        LocalRasterizer renderer;MenuView view;view.identity.page=MenuPage::Screens;
        view.identity.context.inSession=true;view.position=4;view.total=10;view.saveFailed=saveFailureTest;
        const char* labels[]{"Video quality","FPS limit","Cursor","Monitor"};
        const char* details[]{"Fast","15","On",""};view.rowCount=4;
        for(unsigned i=0;i<4;++i) {
            std::strcpy(view.rows[i].label,labels[i]);std::strcpy(view.rows[i].detail,details[i]);
            view.rows[i].enabled=true;view.rows[i].selected=i==1;
        }
        std::array<std::uint16_t,240*6> pixels{};CHECK(renderer.renderHud(view,0,top,rows,pixels.data(),pixels.size()));
        CHECK(std::equal(p,p+count,pixels.begin()));
        for(unsigned row=top;row<top+rows;++row)if(row>=96) {
            CHECK(std::equal(p+(row-top)*240+113,p+(row-top)*240+210,pixels.begin()+(row-top)*240+113));saveFooterSeen=true;
        }
        if(saveFailureTest && top>=96) {
            view.saveFailed=false;CHECK(renderer.renderHud(view,0,top,rows,pixels.data(),pixels.size()));
            if(!std::equal(p,p+count,pixels.begin()))saveFooterDifferent=true;
        }
    }
}
static std::array<std::uint16_t,240*113> retainedHudPixels{};
static void observeFeedbackPixels() {
    if(!hudFeedbackTest || !ackCount || closing)return;
    static const auto pages=[] {
        std::array<std::array<std::uint16_t,240*113>,4> images{};LocalRasterizer renderer;
        for(unsigned n=0;n<4;++n) {
            OperationalHudView view;view.zoomPercent=50; // F ratio200 means 50% zoom.
            view.input.fn=n==1;view.input.mode=n>=2?RemoteMode::Control:RemoteMode::Type;view.input.precise=n==3;
            for(unsigned top=0;top<113;top+=6) {
                const auto rows=std::min(6u,113-top);
                CHECK(renderer.renderHud(view,0,top,rows,images[n].data()+top*240,240*rows));
            }
        }
        return images;
    }();
    if(!feedbackBaseAt && retainedHudPixels==pages[0])feedbackBaseAt=now;
    if(feedbackFnAt && retainedHudPixels==pages[1])feedbackFnSeen=true;
    if(feedbackFnAt && now>=feedbackFnAt+450 && !feedbackControlAt && retainedHudPixels==pages[2])feedbackControlAt=now;
    if(feedbackCaseAt && retainedHudPixels==pages[3])feedbackPreciseSeen=true;
}
static void inspectHudPixels(unsigned top,unsigned rows,const std::uint16_t* p,std::size_t count) {
    if(deviceRecoveryTest) {
        std::copy_n(p,count,deviceRecoveryHudPixels.data()+top*240);
        { // Inspect retained panel pixels after each completed partial update.
            static const auto expected=[] {
                struct Damaged : BlobPort {
                    BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override{size=0;return BlobResult::Corrupt;}
                    BlobResult write(const std::uint8_t*,std::size_t) override{CHECK(false);return BlobResult::WriteFailed;}
                    BlobResult commit() override{CHECK(false);return BlobResult::CommitFailed;}
                } port;
                DeviceSettings applied{10,10,2,4};DeviceSettingsStore store(port);DeviceRecovery owner(store,applied);CHECK(owner.save()==BlobResult::Corrupt);
                LocalRasterizer renderer;std::array<std::uint16_t,240*113> image{};
                for(unsigned y=0;y<113;y+=6)CHECK(renderer.renderHud(owner.view(true),0,y,std::min(6u,113-y),image.data()+y*240,240*std::min(6u,113-y)));
                return image;
            }();
            if(deviceRecoveryHudPixels==expected && !deviceRecoveryHudSeen){deviceRecoveryHudSeen=true;deviceRecoveryHudAt=now;CHECK(!deviceMemory.writes);}
            if(now>=3100 && now<3250 && deviceRecoveryHudPixels!=expected)deviceRecoveryMenuSeen=true;
        }
    }
    if(diagnosticTest) {
        std::copy_n(p,count,diagnosticPixels.data()+top*240);
        { // Inspect retained panel pixels after each completed partial update.
            static const auto expected=[] {
                DiagnosticFacts facts;facts.home.online=true;facts.frameReady=facts.videoSample=facts.calibrationValid=true;
                facts.fps=0;facts.receivedKiBs=12;
                facts.batteryPercent=73;facts.device.available=facts.device.detailedAvailable=true;facts.device.cpuPercent=42;
                facts.device.freeInternalBytes=65536;facts.device.minimumInternalBytes=32768;facts.device.largestInternalBytes=16384;
                DiagnosticLog log;
                if(diagnosticKind==DiagnosticDocumentKind::Events){ControlDiagnostic cause;cause.serial=1;cause.http=403;cause.fault=ControlFault::OperationFailed;CHECK(log.control(cause,0));}
                DiagnosticDocument doc(LocalRasterizer::guideTextWidth);doc.update(facts,log.snapshot());CHECK(doc.open(diagnosticKind,true));
                std::array<std::array<std::uint16_t,240*113>,2> images{};LocalRasterizer renderer;
                for(unsigned n=0;n<2;++n) {
                    for(unsigned y=0;y<113;y+=6)CHECK(renderer.renderHud(doc.view(),0,y,std::min(6u,113-y),images[n].data()+y*240,240*std::min(6u,113-y)));
                    if(!n) {
                        if(diagnosticKind==DiagnosticDocumentKind::Diagnostics || diagnosticKind==DiagnosticDocumentKind::Measures) {
                            while(std::strcmp(doc.view().title,"Video"))doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},doc.view());
                        }else doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},doc.view());
                    }
                }
                return images;
            }();
            if(diagnosticPixels==expected[0])diagnosticHudSeen=true;
            if(diagnosticPixels==expected[1])diagnosticHudNextSeen=true;
        }
    }
    if(guideTest) {
        std::copy_n(p,count,guideHudPixels.data()+top*240);
        { // Inspect retained panel pixels after each completed partial update.
            static const auto expected=[] {
                std::array<std::array<std::uint16_t,240*113>,2> images{};LocalRasterizer renderer;
                Guide guide(LocalRasterizer::guideTextWidth);CHECK(guide.open(true));
                for(unsigned n=0;n<2;++n) {
                    for(unsigned y=0;y<113;y+=6)CHECK(renderer.renderHud(guide.view(),0,y,std::min(6u,113-y),images[n].data()+y*240,240*std::min(6u,113-y)));
                    guide.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},guide.view());
                }
                return images;
            }();
            if(guideHudPixels==expected[0]){guideHudSeen=true;if(now>4500)guideHudReopened=true;}
            if(guideHudPixels==expected[1])guideHudNextSeen=true;
        }
    }
    if(mediaTest) {
        std::copy_n(p,count,audioHudPixels.data()+top*240);
        if(mediaHostFailureTest && !MicrophoneTraceBuild && now>=3700 && now<3820 && top+rows<=23) {
            LocalRasterizer renderer;MenuView expected;expected.identity.page=MenuPage::Audio;
            expected.identity.context.inSession=true;expected.position=4;expected.total=5;expected.rowCount=1;
            std::strcpy(expected.rows[0].label,"Microphone");std::strcpy(expected.rows[0].detail,"MIC: Linux error");expected.rows[0].enabled=true;
            std::array<std::uint16_t,240*6> pixels{};
            CHECK(renderer.renderHud(expected,0,top,rows,pixels.data(),pixels.size()));
            CHECK(std::equal(p,p+count,pixels.begin()));
        }
        if(now>=3700 && now<3820 && !audioFrameSaved && top+rows==113) {
            std::ofstream image(mediaHostFailureTest?".local/native-audio-host-failed.ppm":mediaStartFailureTest?".local/native-audio-failed.ppm":".local/native-audio-menu.ppm",std::ios::binary);
            CHECK(image.good());image<<"P6\n240 135\n255\n";
            for(const auto pixel:audioHudPixels) {
                const char rgb[]{char(((pixel>>11)&31)*255/31),char(((pixel>>5)&63)*255/63),char((pixel&31)*255/31)};
                image.write(rgb,3);
            }
            audioFrameSaved=true;
        }
        if(microphoneTraceTest && top+rows==113) {
            const bool wanted=now>=4050 && now<4400;
            const bool stopped=now>=4530 && now<4900;
            if((wanted && !traceOnFrameSeen) || (stopped && !traceOffFrameSeen)) {
                LocalNavigation navigation(true);MenuContext context{17,true,false,false,false,true,true,wanted};
                navigation.open(true);
                const auto press=[&](Key key){LocalKey input;input.event={0,key,KeyEdge::Down};navigation.accept(input,navigation.snapshot(context),context);};
                press(Key::Tab);press(Key::Tab);press(Key::Enter);
                for(unsigned n=0;n<5;++n)press(Key::Tab);
                auto expected=menuView(navigation,context);applyAudioMenuStatus(expected,{true,true,true,false,6,1,11,0});
                LocalRasterizer renderer;std::array<std::uint16_t,240*113> pixels{};
                for(unsigned y=0;y<113;y+=6)CHECK(renderer.renderHud(expected,0,y,std::min(6u,113-y),pixels.data()+y*240,240*std::min(6u,113-y)));
                if(std::equal(pixels.begin(),pixels.end(),audioHudPixels.begin())) {
                    (wanted?traceOnFrameSeen:traceOffFrameSeen)=true;
                    std::ofstream image(wanted?".local/native-microphone-trace-on.ppm":".local/native-microphone-trace-off.ppm",std::ios::binary);
                    CHECK(image.good());image<<"P6\n240 135\n255\n";
                    for(const auto pixel:audioHudPixels){const char rgb[]{char(((pixel>>11)&31)*255/31),char(((pixel>>5)&63)*255/63),char((pixel&31)*255/31)};image.write(rgb,3);}
                }
            }
        }
    }
    if(lightsTest && !lightPwmFailureTest && now>=3100 && now<3160) {
        LocalRasterizer renderer;MenuView view;view.identity.page=MenuPage::Light;view.identity.context.inSession=true;
        view.lightTarget=LocalAction::TftBrightness;view.brightnessPercent=80;view.saveFailed=lightSaveFailureTest;
        std::strcpy(view.title,"TFT brightness");std::array<std::uint16_t,1440> pixels{};
        CHECK(renderer.renderHud(view,0,top,rows,pixels.data(),pixels.size()));
        CHECK(std::equal(p,p+count,pixels.begin()));lightFrameSeen=true;
    }

}
bool presentBoardHudStrip(unsigned top,unsigned rows,const std::uint16_t* p,std::size_t count) {
    CHECK(top+rows<=113 && count==240*rows && p);
    std::copy_n(p,count,retainedHudPixels.data()+top*240);if(submitted && ackCount>attemptAcksAtStart && !closing)++hudWrites;
    observeFeedbackPixels();
    return true;
}
bool presentBoardHudStatusStrip(unsigned top,unsigned rows,const std::uint16_t* p,std::size_t count) {
    if(mediaTest){CHECK(top+rows<=135 && count==240*rows);std::copy_n(p,count,audioHudPixels.data()+top*240);}
    CHECK(top>=113 && top+rows<=135 && count==240*rows && p);
    std::copy_n(p,count,retainedStatusPixels.data()+(top-113)*240);
    if(idleTest && now>=3400 && now<3600) {
        LocalRasterizer renderer;HudStatusView expected;expected.online=expected.ready=true;expected.batteryPercent=73;expected.cpuPercent=42;
        std::array<std::uint16_t,240*6> pixels{};CHECK(renderer.renderHudStatus(expected,top,rows,pixels.data(),pixels.size()));
        CHECK(std::equal(p,p+count,pixels.begin()));idleStatusSeen=true;
    }
    return true;
}
int boardBatteryLevel(){return 73;}
bool initializeDesktopSessionWorker(){++started;worker.initialized=true;return true;}
void observeDesktopSession(SessionToken token,bool online,std::uint32_t link){if(submitted && !closing && !linkLossTest)CHECK(online && link==1);observed=token;}
bool submitDesktopSession(const DesktopSessionJob& job) {
    CHECK((!submitted || (essentialTest && acknowledged)) && now>=300 && job.token.context==observed.context && job.token.attempt==observed.attempt);
    CHECK(job.link==1 && job.capabilities==((calibrationSkipTest || calibrationRepeatTest?59u:63u)|DesktopImageAdmission|DesktopPackedLossless) && std::strcmp(job.access.desktopPin,"fixture-only")==0);
    if(calibrationTest()) {
        CHECK(calibrationOfferSeen);
        CHECK(!calibrationMenuTest && !calibrationLinkTest);
        if(calibrationSkipTest) {
            CHECK(calibrationSkipSeen && calibrationMemory.saved.empty() && !calibrationMemory.writes);
            if(!calibrationFirstSubmit) {calibrationFirstSubmit=true;return false;}
            CHECK(calibrationHomeSeen);
        }else if(calibrationRepeatTest) {
            CHECK(calibrationRounds==1 && calibrationIndex==17 && calibrationDiscarded && calibrationSkipSeen);
            CHECK(calibrationMemory.saved.empty() && !calibrationMemory.writes);
        }else {
            AffineCalibration map;CHECK(calibrationIndex==17 && calibrationReviewSeen && calibrationHomeSeen);
            CHECK(calibrationMemory.writes==1 && calibrationMemory.commits==1 && calibrationStore.load({320,240,1},map)==BlobResult::Ok);
            if(calibrationRecoveryTest)CHECK(calibrationWarningSeen && wifiMemory.writes==1 && accessMemory.writes==1 && !deviceMemory.writes);
        }
        calibrationDone=true;throw Finished{};
    }
    if(submitTest) {submitRejected=true;return false;}
    copied=job;submitted=true;hudWrites=0;attemptAcksAtStart=ackCount;atConnect=now;worker.phase=DesktopWorkerPhase::Connecting;worker.token=job.token;
    ++attempts;recordIndex=0;closing=barrier=acknowledged=false;
#if CONFIG_CSOS_FRAME_TRACE
    traceFrames=0;traceTileAt=0;
#endif
    worker.session=0x12345678;worker.outbox={worker.session,7};worker.acceptance={};
    worker.acceptance.role=DesktopRole::Desktop;worker.acceptance.width=640;worker.acceptance.height=480;worker.acceptance.capabilities=touchTest && !touchDeclinedTest?31:mediaTest?59:jpegOnlyTest?11:27;worker.acceptance.attempt=job.token.attempt;
    return true;
}
DesktopSessionSnapshot desktopSessionSnapshot(){
    pump();auto result=worker;
    if(diagnosticTest && result.phase==DesktopWorkerPhase::Streaming) {
        const auto seconds=(now-atConnect)/1000;result.receiveSampled=true;result.receiveSampleAt=atConnect+seconds*1000;
        result.receivedBytes=std::uint64_t(seconds)*12288;
    }
    if(deviceRecoveryRelease && deviceRecoveryHudSeen && now>=2800 && !closing)result.phase=DesktopWorkerPhase::Closing;
    if(staleTest && now>=700 && !staleSnapshots && !closing){++result.token.attempt;++staleSnapshots;}
    return result;
}
static DesktopPresentationOwner presentationOwner;
void serviceDesktopPresentation(DesktopPresentationOwner& target){target.sampleTouch(now);}
bool startDesktopPresentation(const PresentationJob& job){
    CHECK(!panel.pending && job.borrowedBand.bytes==localTftBand && job.borrowedBand.capacity==10240);
    borrowedPresentationBand=job.borrowedBand.bytes;
    ++presentationStarts;return presentationOwner.begin(job);
}
PresentationSnapshot desktopPresentationSnapshot(SessionToken token){
    const auto before=presentationOwner.snapshot();
    if(before.token.context!=token.context || before.token.attempt!=token.attempt)return {};
    presentationOwner.step(now);auto result=presentationOwner.snapshot();
    if(touchDelayedTest && now>=700 && result.phase==PresentationPhase::Active && result.frame) {
        // Controlled acquisition/delivery boundary: a500ms physical gesture
        // is delivered over780ms. Exercise the real App/filter/input path.
        static unsigned sample=0;
        static constexpr unsigned delivered[]{700,720,740,1000,1300,1400,1440,1480};
        static constexpr unsigned observed[]{400,420,440,700,880,900,940,980};
        if(sample<8 && now>=delivered[sample])++sample;
        result.touchSequence=10000+sample;result.touchFrame=result.frame;
        result.touchAt=sample?observed[sample-1]:0;
        result.touch=sample && sample<=5?RawTouch{true,200,300,300,true}:RawTouch{};
        result.touchResult=sample?DisplayResult::Ok:DisplayResult::Busy;
    }
    return result;
}
bool configureDesktopPresentation(SessionToken token,PresentationOptions options){
    const auto state=presentationOwner.snapshot();if(state.token.attempt!=token.attempt || state.token.context!=token.context)return false;
    presentationOwner.configure(options);return true;
}
bool stopDesktopPresentation(SessionToken token){
    const auto state=presentationOwner.snapshot();if(state.token.attempt!=token.attempt || state.token.context!=token.context)return false;
    presentationOwner.stop();return true;
}
bool desktopSessionCurrent(SessionToken token){pump();return submitted && !closing && token.context==copied.token.context && token.attempt==copied.token.attempt;}
bool requestDesktopClose(SessionToken token){CHECK(token.attempt==copied.token.attempt);closing=true;pump();return true;}
bool finishDesktopClose(SessionToken token){CHECK(closing && token.attempt==copied.token.attempt && !panel.pending && !heldLease && liveAllocations==0);if(mediaStarts)CHECK(mediaStops && !audioState.running);if(dmaTest)CHECK(heldAt && now-heldAt>=2200);barrier=true;mediaReleaseAt=now;pump();return true;}
bool acknowledgeDesktopRelease(SessionToken token){CHECK(barrier && !quarantineTest && worker.phase==DesktopWorkerPhase::Released && token.attempt==copied.token.attempt);++closedAttempts;acknowledged=true;worker.phase=DesktopWorkerPhase::Idle;return true;}
DesktopOutboxResult queueDesktopCommand(DesktopOutboxToken token,std::uint8_t kind,const std::uint8_t* p,std::size_t size,std::uint32_t at) {
    CHECK(token.session==0x12345678 && token.generation==7 && !barrier);
    if(diagnosticTest && now>=diagnosticLocalAt && now<diagnosticRemoteAt)CHECK(kind!='K' && kind!='D' && kind!='B');
    if(guideTest && now>=3700 && now<4700)CHECK(kind!='K' && kind!='D' && kind!='B');
    if(deviceRecoveryTest && now>=2450 && now<3000)CHECK(kind!='K' && kind!='D' && kind!='B');
    if(deviceRecoveryTest && ackCount && kind=='Q'){CHECK(size==1 && p[0]==2);++deviceRecoveryQualityCommands;}
    if(kind=='D') {
        CHECK(touchTest && !touchDeclinedTest && size==9 && !closing);
        touchClicks.emplace_back(p,p+size);
        CHECK((touchClicks.size()==1 && ackCount==1) || (touchClicks.size()==2 && ackCount==2));
    }
    if(kind=='Y') {
        CHECK(!jpegOnlyTest && ackCount && size==1 && p[0]==1);++losslessRequests;
        if(losslessRequestFailureTest)return DesktopOutboxResult::Fault;
    }
    if(kind=='Q' && !ackCount){CHECK(size==1 && p[0]==(preferencesTest?2:1));startupSettings|=1;}
    if(kind=='L' && !ackCount){CHECK(size==1 && p[0]==(preferencesTest?20:255));startupSettings|=2;}
    if(preferencesTest && ackCount && kind=='Q'){CHECK(size==1 && !p[0]);preferenceCommands|=1;}
    if(preferencesTest && ackCount && kind=='L'){CHECK(size==1 && p[0]==15);preferenceCommands|=2;}
#if CONFIG_CSOS_FPS_PROBE
    if(kind=='L'){CHECK(size==1);probeCap=p[0];++probeQueuedCaps;}
#endif
    if(kind=='A')CHECK(startupSettings==3);
    if(lightsTest && kind=='A' && blankAt && !tftLights.back())ackWhileDark=true;
    if(lightsTest && kind=='K' && size==2 && p[1]=='a' && p[0] && blankAt && !tftLights.back())typedWhileDark=true;
    if(kind=='A') {CHECK(!panel.pending && size==4);++ackCount;if(ackCount==2 && !essentialTest && !touchTest)CHECK(hudWrites>0);}
    if(kind=='K' && size==2 && p[1]=='a') {if(p[0])inputSeen=true;else inputReleased=true;}
    if(essentialTest && kind=='K' && p[0]) {
        if(attempts==1 && !essentialFailed) {essentialFailed=true;return DesktopOutboxResult::Fault;}
        if(attempts==2)secondTyping=true;
    }
    const auto result=uplink.enqueue({kind,std::uint16_t(size),token.session},p,size,at);
    std::uint8_t bytes[1400];uplink.batch(bytes,sizeof bytes,at);
    return result==DesktopUplinkResult::Queued?DesktopOutboxResult::Queued:DesktopOutboxResult::Fault;
}
bool takeDesktopRecord(DesktopReceivedRecord& out) {
    auto& index=recordIndex;
    if(closing || worker.phase!=DesktopWorkerPhase::Streaming || cancelTest || index>=(oldQualityFrameTest?6u:4u)
        || (index>=2 && (lightsTest?(!blankAt || now<blankAt+50):now<1850)) || (index>=4 && now<2500))return false;
    CHECK(!heldLease);out={};
    if(index%2==0) {
#if CONFIG_CSOS_FRAME_TRACE
        traceTileAt=now*1000;
#endif
        const bool compressed=prematureLosslessTest || (losslessTest && index==2);
        auto& data=compressed?lossless:jpeg;
        out.header={std::uint8_t(compressed?'J':'T'),std::uint16_t(data.size()+12),0x12345678};
        out.image={0,0,32,std::uint16_t(compressed?16:32),std::uint32_t(data.size()),compressed};
        out.lease={data.data(),8192,0x12345678,index+1,0};heldLease=true;
    }else {
        out.header={'F',11,0x12345678};out.small[0]=(index+1)/2;out.small[4]=200;out.small[6]=0;out.small[7]=3;out.small[8]=preferencesTest?2:1;out.small[9]=1;out.small[10]=mediaTest?112:jpegOnlyTest?16:48;
#if CONFIG_CSOS_FRAME_TRACE
        out.trace={traceTileAt,traceTileAt,now*1000,1};++traceFrames;
#endif
    }
    ++index;return true;
}
const std::uint8_t* desktopImageBytes(const DesktopImageLease& lease,std::size_t& size){CHECK(heldLease && (lease.bytes==jpeg.data() || lease.bytes==lossless.data()));size=lease.bytes==jpeg.data()?jpeg.size():lossless.size();return lease.bytes;}
bool releaseDesktopImage(const DesktopImageLease& lease){
    CHECK(heldLease && (lease.bytes==jpeg.data() || lease.bytes==lossless.data()));
    CHECK(!panel.pending || (dmaTest && panel.retained!=jpeg.data() && now-heldAt>=2000));
    if(leaseTest && !releaseAttempts++){return false;}
    heldLease=false;++releasedLeases;return true;
}
KeypadSample pollBoard() {
    if(calibrationTest())return calibrationKey();
    if(hudFeedbackTest) {
        static unsigned stage=0;
        if(stage==0 && now>=400){++stage;return {KeypadKind::Pressed,13,2};}
        if(stage==1 && now>=403){++stage;return {KeypadKind::Released,13,2};}
        if(stage==2 && feedbackBaseAt && now>=feedbackBaseAt+3){++stage;feedbackFnAt=now;return {KeypadKind::Pressed,0,2};}
        if(stage==3 && now>=feedbackFnAt+3){++stage;return {KeypadKind::Released,0,2};}
        if(stage==4 && now>=feedbackFnAt+140){++stage;return {KeypadKind::Pressed,0,2};}
        if(stage==5 && now>=feedbackFnAt+143){++stage;return {KeypadKind::Released,0,2};}
        if(stage==6 && now>=feedbackFnAt+300){++stage;feedbackWritesAtTyping=hudWrites;return {KeypadKind::Pressed,2,2};}
        if(stage==7 && now>=feedbackFnAt+306){++stage;return {KeypadKind::Released,2,2};}
        if(stage==8 && now>=feedbackFnAt+450){++stage;return {KeypadKind::Pressed,1,3};}
        if(stage==9 && now>=feedbackFnAt+453){++stage;return {KeypadKind::Released,1,3};}
        if(stage==10 && feedbackControlAt && now>=feedbackControlAt+3){++stage;feedbackCaseAt=now;return {KeypadKind::Pressed,1,2};}
        if(stage==11 && now>=feedbackCaseAt+3){++stage;return {KeypadKind::Released,1,2};}
        if(stage==12 && now>=feedbackFnAt+600){++stage;return {KeypadKind::Pressed,1,3};}
        if(stage==13 && now>=feedbackFnAt+1610){++stage;return {KeypadKind::Released,1,3};}
        if(stage==14 && now>=feedbackFnAt+1700){++stage;return {KeypadKind::Pressed,1,3};}
        if(stage==15 && now>=feedbackFnAt+1703){++stage;return {KeypadKind::Released,1,3};}
        return {KeypadKind::Empty};
    }
    if(touchCancelTest) {
        static unsigned step=0;
        if(!step && now>=400){++step;return {KeypadKind::Pressed,13,2};}
        if(step==1 && now>=403){++step;return {KeypadKind::Released,13,2};}
        return {KeypadKind::Empty};
    }
    struct Step{unsigned at,col,row;bool down;};
    if(bleTrialTest) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},
                {800,1,3,true},{1810,1,3,false}};
            const auto press=[&](unsigned at,unsigned col,unsigned row){out.push_back({at,col,row,true});out.push_back({at+3,col,row,false});};
            for(unsigned n=0;n<5;++n)press(1900+20*n,0,1);
            press(2020,13,2);press(2500,13,2); // Open BLE test, then its presented Start.
            press(2800,1,3);press(3000,2,2); // Close local menu, type remotely.
            out.push_back({3100,1,3,true});out.push_back({4110,1,3,false});
            for(unsigned n=0;n<5;++n)press(4300+20*n,0,1);
            press(4500,13,2);press(5000,0,1);press(5050,13,2); // Scan.
            press(5400,0,1);press(5450,13,2); // Stop.
            press(5800,0,1);press(5850,13,2); // Start again, then disconnect.
            press(6200,0,0);
            for(unsigned n=0;n<5;++n)press(6500+20*n,0,1);
            press(6700,13,2);press(7100,13,2);
            return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at) {
            const auto value=steps[index++];
            if(value.down && value.at==2500) {
                CHECK(completedLocalFrame.type==2 && completedLocalFrame.page==unsigned(MenuPage::BleTest));
                std::ofstream image(".local/native-ble-menu.ppm",std::ios::binary);
                image<<"P6\n240 113\n255\n";
                for(auto pixel:retainedHudPixels) {
                    const char rgb[]{char((pixel>>11)*255/31),char(((pixel>>5)&63)*255/63),char((pixel&31)*255/31)};
                    image.write(rgb,3);
                }
            }
            return {value.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(value.col),std::uint8_t(value.row)};
        }
        return {KeypadKind::Empty};
    }
    if(deviceRecoveryTest) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false}};
            const auto press=[&](unsigned at,unsigned col,unsigned row){out.push_back({at,col,row,true});out.push_back({at+3,col,row,false});};
            press(1900,0,1);press(1920,0,1);press(1940,0,1);press(2020,13,2);press(2100,0,1);press(2230,13,2);
            press(2320,0,1);press(2340,0,1);press(2360,0,1);press(2450,13,2);press(2456,13,2);press(2800,deviceRecoveryCancel?1:13,deviceRecoveryCancel?3:2);
            press(3100,0,0);press(3300,0,0);press(3400,0,1);press(3550,13,2);press(3700,13,2);return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at) {
            if(deviceRecoveryRelease && steps[index].at>=2800)return {KeypadKind::Empty};
            if(steps[index].at>=2800 && (!deviceRecoveryHudSeen || now<deviceRecoveryHudAt+60))return {KeypadKind::Empty};
            const auto step=steps[index++];if(step.at==2459)CHECK(!deviceMemory.writes);
            return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.col),std::uint8_t(step.row)};
        }
        return {KeypadKind::Empty};
    }
    if(diagnosticTest) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false}};
            unsigned at=1900;const auto press=[&](unsigned col,unsigned row){out.push_back({at,col,row,true});out.push_back({at+3,col,row,false});at+=200;};
            for(unsigned n=0;n<3;++n)press(0,1);
            press(13,2);for(unsigned n=0;n<4;++n)press(0,1);press(13,2);
            const unsigned selection=diagnosticKind==DiagnosticDocumentKind::Diagnostics?1:diagnosticKind==DiagnosticDocumentKind::Events?2:diagnosticKind==DiagnosticDocumentKind::Measures?3:4;
            for(unsigned n=0;n<selection;++n)press(0,1);
            diagnosticLocalAt=at;press(13,2);for(unsigned n=0;n<5;++n)press(11,3);press(13,2);press(0,0);press(13,2);press(1,3);diagnosticRemoteAt=at;press(2,2);
            out.push_back({at,1,3,true});at+=1010;out.push_back({at,1,3,false});at+=200;
            for(unsigned n=0;n<4;++n)press(0,1);
            press(13,2);press(13,2);return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at){const auto step=steps[index++];return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.col),std::uint8_t(step.row)};}
        return {KeypadKind::Empty};
    }
    if(guideTest) {
        static const std::vector<Step> steps=[] {
            std::vector<Step> out{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false}};
            unsigned at=1900;const auto press=[&](unsigned col,unsigned row){out.push_back({at,col,row,true});out.push_back({at+3,col,row,false});at+=200;};
            for(unsigned n=0;n<3;++n)press(0,1);
            press(13,2);
            for(unsigned n=0;n<4;++n)press(0,1);
            press(13,2);press(13,2);
            press(11,3);press(13,2);press(0,0);press(13,2);press(1,3);press(2,2);
            out.push_back({at,1,3,true});at+=1010;out.push_back({at,1,3,false});at+=200;
            for(unsigned n=0;n<4;++n)press(0,1);
            press(13,2);press(13,2);
            return out;
        }();
        static unsigned index=0;
        if(index<steps.size() && now>=steps[index].at){const auto step=steps[index++];return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.col),std::uint8_t(step.row)};}
        return {KeypadKind::Empty};
    }
    static const Step normal[]{
        {400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},
        {800,1,3,true},{1810,1,3,false},
        {1900,0,1,true},{1903,0,1,false},{1920,0,1,true},{1923,0,1,false},
        {1940,0,1,true},{1943,0,1,false},{1960,0,1,true},{1963,0,1,false},
        {2050,13,2,true},{2053,13,2,false},{2200,13,2,true},{2203,13,2,false}};
    static const Step cancel[]{ {400,13,2,true},{403,13,2,false},{450,1,3,true},{453,1,3,false} };
    static const Step stop[]{
        {400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false},
        {1900,0,1,true},{1903,0,1,false},{1920,0,1,true},{1923,0,1,false},{1940,0,1,true},{1943,0,1,false},
        {2020,13,2,true},{2023,13,2,false},
        {2120,0,1,true},{2123,0,1,false},{2140,0,1,true},{2143,0,1,false},{2160,0,1,true},{2163,0,1,false},
        {2230,13,2,true},{2233,13,2,false},{2320,0,1,true},{2323,0,1,false},{2340,0,1,true},{2343,0,1,false},
        {2420,13,2,true},{2423,13,2,false},{2530,13,2,true},{2533,13,2,false}};
    static const Step scroll[]{
        {400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false},
        {1900,0,1,true},{1903,0,1,false},{1920,0,1,true},{1923,0,1,false},{1940,0,1,true},{1943,0,1,false},
        {2020,13,2,true},{2023,13,2,false},
        {2100,0,1,true},{2103,0,1,false},{2120,0,1,true},{2123,0,1,false},{2140,0,1,true},{2143,0,1,false},{2160,0,1,true},{2163,0,1,false},
        {2230,13,2,true},{2233,13,2,false},
        {2320,0,1,true},{2323,0,1,false},{2340,0,1,true},{2343,0,1,false},{2360,0,1,true},{2363,0,1,false},
        {5000,1,3,true},{5003,1,3,false},{5100,1,3,true},{6110,1,3,false},
        {6200,0,1,true},{6203,0,1,false},{6220,0,1,true},{6223,0,1,false},{6240,0,1,true},{6243,0,1,false},{6260,0,1,true},{6263,0,1,false},
        {6350,13,2,true},{6353,13,2,false},{6500,13,2,true},{6503,13,2,false}};
    static const Step essential[]{
        {400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},
        {1200,13,2,true},{1203,13,2,false},{1550,2,2,true},{1560,2,2,false},
        {1600,1,3,true},{2610,1,3,false},
        {2700,0,1,true},{2703,0,1,false},{2720,0,1,true},{2723,0,1,false},{2740,0,1,true},{2743,0,1,false},{2760,0,1,true},{2763,0,1,false},
        {2850,13,2,true},{2853,13,2,false},{3000,13,2,true},{3003,13,2,false}};
    static const Step preferences[]{
        {400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false},
        {1900,0,1,true},{1903,0,1,false},{1920,0,1,true},{1923,0,1,false},{1940,0,1,true},{1943,0,1,false},{2020,13,2,true},{2023,13,2,false},
        {2100,0,1,true},{2103,0,1,false},{2230,13,2,true},{2233,13,2,false},
        {2320,0,1,true},{2323,0,1,false},{2340,0,1,true},{2343,0,1,false},{2360,0,1,true},{2363,0,1,false},{2450,13,2,true},{2453,13,2,false},
        {2520,0,1,true},{2523,0,1,false},{2620,13,2,true},{2623,13,2,false},
        {2800,0,0,true},{2803,0,0,false},{2900,0,0,true},{2903,0,0,false},
        {3000,0,1,true},{3003,0,1,false},{3100,13,2,true},{3103,13,2,false},{3220,13,2,true},{3223,13,2,false}};
    static const std::vector<Step> lights=[] {
        std::vector<Step> steps{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false}};
        unsigned at=1900;
        const auto press=[&](unsigned col,unsigned row){steps.push_back({at,col,row,true});steps.push_back({at+3,col,row,false});at+=160;};
        const auto tabs=[&](unsigned n){while(n--)press(0,1);};
        tabs(3);press(13,2);tabs(1);press(13,2);press(13,2); // Quick -> Tools -> Screens -> TFT light adjustment
        for(unsigned n=0;n<12;++n)press(12,3); // slash: clamp at10, do not wrap/save unchanged boundaries
        for(unsigned n=0;n<12;++n)press(10,3); // comma: clamp at1
        press(0,0);tabs(2);press(13,2); // return then blank TFT
        press(1,3);press(2,2); // close controls, type while dark
        steps.push_back({at,1,3,true});at+=1010;steps.push_back({at,1,3,false});at+=160;
        tabs(3);press(13,2);tabs(1);press(13,2);press(13,2);press(12,3); // changed TFT brightness restores its light
        press(0,0);tabs(1);press(13,2);press(10,3); // HUD brightness3 ->2
        press(0,0);tabs(1);press(13,2);press(1,3); // blank again, close controls
        steps.push_back({at,1,3,true});at+=1010;steps.push_back({at,1,3,false});at+=160;
        tabs(4);press(13,2);press(13,2); // explicit Disconnect confirmation
        return steps;
    }();
    static const Step offlineLight[]{
        {400,0,1,true},{403,0,1,false},{560,13,2,true},{563,13,2,false}, // Home Manage
        {720,0,1,true},{723,0,1,false},{880,13,2,true},{883,13,2,false}, // Tools -> Screens
        {1040,13,2,true},{1043,13,2,false},{2200,12,3,true},{2203,12,3,false}};
    static const std::vector<Step> media=[] {
        std::vector<Step> steps{{400,13,2,true},{403,13,2,false},{720,2,2,true},{730,2,2,false},{800,1,3,true},{1810,1,3,false}};
        unsigned at=1900;
        const auto press=[&](unsigned col,unsigned row){steps.push_back({at,col,row,true});steps.push_back({at+3,col,row,false});at+=160;};
        press(13,2);press(0,1);press(13,2); // Quick microphone on, playback off.
        press(0,1);press(13,2); // Existing Audio levels.
        press(0,1);press(0,1);press(12,3); // Volume +1.
        press(0,1);press(12,3);press(0,1);press(12,3); // Mic/output gain +1.
        if(microphoneTraceTest){press(0,1);press(13,2);at+=320;press(13,2);at+=320;} // Source sixth item On then Off.
        press(0,0);press(0,1);press(0,1);press(13,2);press(13,2); // Back, Disconnect, confirm.
        return steps;
    }();
    static unsigned index=0;const auto* steps=mediaTest?media.data():offlineLightFailureTest?offlineLight:lightsTest?lights.data():cancelTest?cancel:stopTest?stop:scrollTest?scroll:essentialTest?essential:preferencesTest?preferences:normal;
    const auto count=mediaTest?media.size():offlineLightFailureTest?sizeof offlineLight/sizeof *offlineLight:lightsTest?lights.size():cancelTest?sizeof cancel/sizeof *cancel:stopTest?sizeof stop/sizeof *stop:scrollTest?sizeof scroll/sizeof *scroll:essentialTest?sizeof essential/sizeof *essential:preferencesTest?sizeof preferences/sizeof *preferences:sizeof normal/sizeof *normal;
    if(index<count && now>=steps[index].at+(idleTest && index>=4?4200u:touchTest && index>=4?2000u:0u)){const auto step=steps[index++];return {step.down?KeypadKind::Pressed:KeypadKind::Released,std::uint8_t(step.col),std::uint8_t(step.row)};}
    return {KeypadKind::Empty};
}
}
void* heap_caps_malloc(std::size_t size,unsigned caps){CHECK(size==10240 && caps==7 && !liveAllocations);if(noMemoryTest && ++allocationCalls==1)return nullptr;++liveAllocations;return std::malloc(size);}
void* heap_caps_aligned_alloc(std::size_t alignment,std::size_t size,unsigned caps){CHECK(alignment==16);auto* p=heap_caps_malloc(size,caps);CHECK(!(reinterpret_cast<std::uintptr_t>(p)&15));return p;}
void heap_caps_free(void* p){CHECK(p && p!=borrowedPresentationBand && liveAllocations && !panel.pending);--liveAllocations;std::free(p);}
std::int64_t esp_timer_get_time(){return std::int64_t(now)*1000;}
void vTaskDelay(TickType_t delay){
    now+=delay;
    if(hudFeedbackTest && feedbackFnAt) {
        if(now>=feedbackFnAt+90)CHECK(feedbackFnSeen);
        if(feedbackCaseAt && now>=feedbackCaseAt+90)CHECK(feedbackPreciseSeen);
        if(now>=feedbackFnAt+400 && now<feedbackFnAt+450){CHECK(hudWrites==feedbackWritesAtTyping);feedbackTypingQuiet=true;}
        if(now>=feedbackFnAt+1950 && !closing && worker.phase==DesktopWorkerPhase::Streaming)CHECK(requestDesktopClose(copied.token));
    }
    static unsigned inspectAt;
    if(idleTest && now>=3400 && now<3600) {
        LocalRasterizer renderer;HudStatusView expected;expected.online=expected.ready=true;expected.batteryPercent=73;expected.cpuPercent=42;
        for(unsigned top=113;top<135;top+=6) {
            const auto rows=std::min(6u,135-top);std::array<std::uint16_t,1440> pixels{};
            CHECK(renderer.renderHudStatus(expected,top,rows,pixels.data(),pixels.size()));
            CHECK(std::equal(pixels.begin(),pixels.begin()+240*rows,retainedStatusPixels.begin()+(top-113)*240));
        }
        idleStatusSeen=true;
    }
    if(now>=inspectAt) {
        inspectAt=now+20;
        for(unsigned top=0;top<113;top+=6) {
            const auto rows=std::min(6u,113-top);
            inspectHudPixels(top,rows,retainedHudPixels.data()+top*240,240*rows);
        }
    }
    if(preferencesTest && now>=2720 && now<2740 && !saveFooterSeen)for(unsigned top=0;top<113;top+=6) {
        const auto rows=std::min(6u,113-top);
        inspectPreferences(top,rows,retainedHudPixels.data()+top*240,240*rows);
    }
    if(scrollTest && now>=2500 && now<2700){std::copy_n(retainedHudPixels.data()+48*240,21*240,initialRow.data());initialRowSeen=true;}
    if(scrollTest && now>=4500 && now<4700){std::copy_n(retainedHudPixels.data()+48*240,21*240,scrolledRow.data());scrolledRowSeen=true;}
#if CONFIG_CSOS_USB_HEALTH
    // Let the next sparse sample observe retained uncertain cleanup.
    if(quarantineTest && now<=5400)return;
#endif
    if(now>(calibrationTest()?120000u:bleTrialTest?7500u:deviceRecoveryTest?4500u:lightsTest?20000u:diagnosticTest?11500u:guideTest?9000u:microphoneTraceTest?8000u:mediaTest || touchTest?6000u:scrollTest || idleTest?7200u:3400u)) {
        if(calibrationTest())std::fprintf(stderr,"calibration timeout: target=%u rounds=%u reads=%u release=%u active=%u offer=%u skip=%u review=%u discarded=%u home=%u\n",
            calibrationIndex,calibrationRounds,calibrationReads,calibrationReleases,calibrationTargetActive,
            calibrationOfferSeen,calibrationSkipSeen,calibrationReviewSeen,calibrationDiscarded,calibrationHomeSeen);
        throw Finished{};
    }
}
int main(int argc,char** argv) {
#if CONFIG_CSOS_BLE_TRIAL
    bleTrialTest=argc==3 && (std::strcmp(argv[2],"ble-trial")==0 || std::strcmp(argv[2],"ble-trial-refused")==0);
    bleTrialRefused=argc==3 && std::strcmp(argv[2],"ble-trial-refused")==0;
#endif
    hudFeedbackTest=argc==3 && std::strcmp(argv[2],"hud-feedback")==0;
    deviceRecoveryRelease=argc==3 && std::strcmp(argv[2],"device-recovery-release")==0;
    deviceRecoveryCancel=argc==3 && std::strcmp(argv[2],"device-recovery-cancel")==0;
    deviceRecoveryTest=deviceRecoveryRelease || deviceRecoveryCancel || (argc==3 && std::strcmp(argv[2],"device-recovery")==0);
    CHECK(argc==3);cancelTest=std::strcmp(argv[2],"cancel")==0;quarantineTest=std::strcmp(argv[2],"quarantine")==0;stopTest=std::strcmp(argv[2],"stop")==0;
    touchDeclinedTest=std::strcmp(argv[2],"touch-declined")==0;touchFaultTest=std::strcmp(argv[2],"touch-fault")==0;
    touchCancelTest=std::strcmp(argv[2],"touch-cancel")==0;
    guideTest=std::strcmp(argv[2],"guide")==0;
    const char* diagnosticNames[]{"diagnostics","measures","events","info"};
    for(unsigned n=0;n<4;++n)if(std::strcmp(argv[2],diagnosticNames[n])==0){diagnosticTest=true;diagnosticKind=static_cast<DiagnosticDocumentKind>(n);}
    touchDelayedTest=std::strcmp(argv[2],"touch-delayed")==0;
    touchTest=touchDelayedTest || touchDeclinedTest || touchFaultTest || std::strcmp(argv[2],"touch")==0;
    calibrationRecoveryTest=std::strcmp(argv[2],"calibration-recovery")==0;
    calibrationSkipTest=std::strcmp(argv[2],"calibration-skip")==0;calibrationSaveTest=calibrationRecoveryTest || std::strcmp(argv[2],"calibration-save")==0;
    calibrationRepeatTest=std::strcmp(argv[2],"calibration-repeat-discard")==0;calibrationMenuTest=std::strcmp(argv[2],"calibration-menu")==0;
    calibrationLinkTest=std::strcmp(argv[2],"calibration-link-change")==0;
    mediaStartFailureTest=std::strcmp(argv[2],"audio-start-failure")==0;mediaHostFailureTest=std::strcmp(argv[2],"audio-host-failure")==0;
    microphoneTraceTest=std::strcmp(argv[2],"microphone-trace")==0;
    audioPreferencesFailure=std::strcmp(argv[2],"audio-save-failure")==0;
    audioPreferencesTest=audioPreferencesFailure || std::strcmp(argv[2],"audio-preferences")==0;
    mediaTest=audioPreferencesTest || microphoneTraceTest || mediaStartFailureTest || mediaHostFailureTest || std::strcmp(argv[2],"audio")==0;
    staleTest=std::strcmp(argv[2],"stale")==0;noMemoryTest=std::strcmp(argv[2],"memory")==0;linkLossTest=std::strcmp(argv[2],"link-loss")==0;
    leaseTest=std::strcmp(argv[2],"lease")==0;
    scrollTest=std::strcmp(argv[2],"scroll")==0;
    essentialTest=std::strcmp(argv[2],"essential")==0 || std::strcmp(argv[2],"essential-auth")==0;
    dmaTest=std::strcmp(argv[2],"dma")==0;
    submitTest=std::strcmp(argv[2],"submit")==0;authTest=std::strcmp(argv[2],"auth")==0 || std::strcmp(argv[2],"essential-auth")==0;
    idleTest=std::strcmp(argv[2],"idle")==0;
    uncertainSaveTest=std::strcmp(argv[2],"save-uncertain")==0;
    oldQualityFrameTest=std::strcmp(argv[2],"preferences-old-frame")==0;
    losslessTest=std::strcmp(argv[2],"lossless")==0;prematureLosslessTest=std::strcmp(argv[2],"lossless-premature")==0;
    losslessRequestFailureTest=std::strcmp(argv[2],"lossless-request-failure")==0;jpegOnlyTest=std::strcmp(argv[2],"jpeg-only")==0;
    lightSaveFailureTest=std::strcmp(argv[2],"lights-save-failure")==0;
    offlineLightFailureTest=std::strcmp(argv[2],"lights-offline-failure")==0;
    lightPwmFailureTest=offlineLightFailureTest || std::strcmp(argv[2],"lights-pwm-failure")==0;
    lightsTest=lightSaveFailureTest || lightPwmFailureTest || std::strcmp(argv[2],"lights")==0;
    saveFailureTest=uncertainSaveTest || std::strcmp(argv[2],"save-failure")==0;preferencesTest=saveFailureTest || oldQualityFrameTest || std::strcmp(argv[2],"preferences")==0;
    std::ifstream fixture(argv[1],std::ios::binary);CHECK(fixture.good());jpeg.assign(std::istreambuf_iterator<char>(fixture),{});
    if(losslessTest || prematureLosslessTest) {
        std::ifstream compressed(std::filesystem::path(argv[1]).replace_extension(".zlib"),std::ios::binary);CHECK(compressed.good());
        lossless.assign(std::istreambuf_iterator<char>(compressed),{});
    }
    WifiProfiles profiles;WifiProfile profile{};std::strcpy(profile.ssid,"fixture-network");std::strcpy(profile.password,"fixture-pass");CHECK(profiles.remember(profile));CHECK(wifiStore.save(profiles)==BlobResult::Ok);
    AccessSettings access;std::strcpy(access.name,"sample");std::strcpy(access.githubToken,"fixture-token");std::strcpy(access.serviceUser,"fixture-user");std::strcpy(access.servicePassword,"fixture-pass");std::strcpy(access.desktopPin,"fixture-only");CHECK(accessStore.save(access)==BlobResult::Ok);
    if(deviceRecoveryTest)deviceMemory.saved={1};
    if(preferencesTest) {CHECK(deviceStore.save({3,7,2,2})==BlobResult::Ok);deviceMemory.failCommit=saveFailureTest;deviceMemory.applyBeforeFailure=uncertainSaveTest;}
    if(lightsTest){CHECK(deviceStore.save({3,7,1,4})==BlobResult::Ok);deviceMemory.failCommit=lightSaveFailureTest;}
    if(audioPreferencesTest){CHECK(deviceStore.save({10,10,1,4,7,3,5})==BlobResult::Ok);deviceMemory.failCommit=audioPreferencesFailure;}
    // Existing desktop scenarios describe an already calibrated NEW installation.
    if(!calibrationTest() || calibrationMenuTest)CHECK(calibrationStore.saveAccepted({320,240,1},{.1,0,0,0,.1,0})==BlobResult::Ok);
    if(calibrationRecoveryTest)calibrationMemory.saved.resize(64);
#if CONFIG_CSOS_USB_HEALTH
    beginUsbHealthReplay();
#endif
    try {runApplication();CHECK(touchFaultTest && touchFaultSeen);}catch(const Finished&){}
#if CONFIG_CSOS_BLE_TRIAL
    if(bleTrialTest) {
        if(bleTrialRefused)CHECK(bleTrialCommands==std::vector<BleTrialCommand>({BleTrialCommand::Start,BleTrialCommand::Start}));
        else CHECK(bleTrialCommands==std::vector<BleTrialCommand>({BleTrialCommand::Start,BleTrialCommand::Scan,BleTrialCommand::Stop,BleTrialCommand::Start}));
        CHECK(bleTrialReleased && bleTrialStatus.phase==BleTrialPhase::Off);
    }
#endif
#if CONFIG_CSOS_USB_HEALTH
    checkUsbHealthReplay(idleTest,quarantineTest);
#endif
#if CONFIG_CSOS_INPUT_TELEMETRY
    if(std::strcmp(argv[2],"normal")==0)CHECK(inputKeyRows && inputSessionRows);
    if(idleTest)CHECK(inputSessionRows>=3);
    if(diagnosticTest || lightsTest)CHECK(inputStatusRows);
    if(touchTest && !touchFaultTest && !touchDeclinedTest && !touchCancelTest)CHECK(inputClickRows==touchClicks.size());
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
    const auto media=applicationMedia.take();CHECK(media.frames==ackCount && media.tiles<=releasedLeases);
    if(std::strcmp(argv[2],"normal")==0)CHECK(media.frames==2 && media.tiles==2 && mediaJpegCalls==2 && mediaDmaCalls==4);
    if(cancelTest || noMemoryTest || dmaTest)CHECK(!media.frames && !media.tiles);
    if(preferencesTest)CHECK(mediaSaveCalls>=2);
#endif
#if CONFIG_CSOS_UI_TRACE
    if(std::strcmp(argv[2],"normal")==0 || idleTest){CHECK(uiChanges && uiCycles && uiBoundaries>10 && uiFirstChange>=1800 && uiRejected);}
    if(cancelTest || noMemoryTest || dmaTest)CHECK(!uiChanges && !uiBoundaries);
#endif
#if CONFIG_CSOS_FRAME_TRACE
    CHECK(traceDumps==closedAttempts && (!closedAttempts || traceRefused));
#endif
#if CONFIG_CSOS_FPS_PROBE
    CHECK(probeExits==closedAttempts && probeSelects==probeQueuedCaps);
#endif
    if(touchTest) {
        CHECK(started==1 && submitted && barrier && acknowledged && !liveAllocations && !heldLease);
        if(touchFaultTest)CHECK(touchFaultSeen && failureNotice && touchClicks.empty());
        else if(touchDeclinedTest)CHECK(!desktopTouchReads && !failureNotice && touchClicks.empty());
        else if(touchDelayedTest) {
            CHECK(!failureNotice && touchClicks.size()==1);
            CHECK(touchClicks[0]==std::vector<std::uint8_t>({1,0,0,0,20,0,30,0,0}));
        }else {
            CHECK(desktopTouchReads && !failureNotice && touchClicks.size()==2);
            CHECK(touchClicks[0]==std::vector<std::uint8_t>({1,0,0,0,20,0,30,0,1}));
            CHECK(touchClicks[1]==std::vector<std::uint8_t>({1,0,0,0,120,0,90,0,0}));
        }
        std::printf("PASS actual application calibrated desktop (%s), real projection/filter/gesture/frame/cleanup; simulated hardware\n",argv[2]);return 0;
    }
    if(calibrationTest()) {
        CHECK(calibrationDone && !liveAllocations);
        if(calibrationMenuTest) {AffineCalibration map;CHECK(!submitted && calibrationMemory.writes==1 && calibrationStore.load({320,240,1},map)==BlobResult::Ok && map.a==.1);}
        if(calibrationLinkTest)CHECK(!submitted && !calibrationMemory.writes);
        std::printf("PASS actual application calibration flow (%s), real core/store/render/display loop; simulated hardware\n",argv[2]);return 0;
    }
    CHECK(!tftLights.empty() && tftLights.front()==((lightsTest || preferencesTest)?179u:255u));
    CHECK(!hudLights.empty() && hudLights.front()==((lightsTest || preferencesTest)?70u:140u));
    if(offlineLightFailureTest) {
        CHECK(!submitted && lightPwmFailed && lightFailureNotice && deviceMemory.writes==1 && deviceMemory.commits==1);
        std::puts("PASS pre-session PWM failure remains visible without session or successful save");return 0;
    }
    if(submitTest) {
        CHECK(started==1 && submitRejected && failureNotice && !submitted && !barrier && !liveAllocations && !ackCount);
        std::puts("PASS actual application explicit desktop submission rejection (no acquired native owner)");return 0;
    }
    CHECK(presentationStarts<=attempts);
    if(std::strcmp(argv[2],"normal")==0)CHECK(presentationStarts==1);
    CHECK(started==1 && submitted && barrier && liveAllocations==0 && !heldLease);
    if(std::strcmp(argv[2],"normal")==0 || linkLossTest)
        CHECK(std::all_of(panel.restoredAfterDesktop.begin(),panel.restoredAfterDesktop.end(),[](bool row){return row;}));
    if(deviceRecoveryTest) {
        CHECK(deviceRecoveryHudSeen && (deviceRecoveryRelease?deviceRecoveryHomeSeen:deviceRecoveryMenuSeen) && deviceRecoveryQualityCommands==1 && acknowledged && inputSeen && inputReleased);
        if(deviceRecoveryCancel || deviceRecoveryRelease)CHECK(deviceMemory.saved==std::vector<std::uint8_t>{1} && !deviceMemory.writes);
        else {DeviceSettings loaded;CHECK(deviceStore.load(loaded)==BlobResult::Ok && loaded.hudBrightness==10 && loaded.tftBrightness==10 && loaded.quality==2 && loaded.fpsCap==4 && deviceMemory.writes==1);}
        CHECK(wifiMemory.writes==1 && accessMemory.writes==1 && calibrationMemory.writes==1);
    }
    if(diagnosticTest) {
        if(!diagnosticHudSeen || !diagnosticHudNextSeen || !acknowledged)std::fprintf(stderr,"doc replay seen=%u next=%u released=%u detailed=%u\n",diagnosticHudSeen,diagnosticHudNextSeen,acknowledged,diagnosticResourceCalls);
        CHECK(diagnosticHudSeen && diagnosticHudNextSeen && acknowledged && !stopRequests);
        CHECK(bool(diagnosticResourceCalls)==(diagnosticKind==DiagnosticDocumentKind::Diagnostics || diagnosticKind==DiagnosticDocumentKind::Measures));
    }
    if(guideTest)CHECK(guideHudSeen && guideHudNextSeen && guideHudReopened && acknowledged && inputSeen && inputReleased);
    CHECK(quarantineTest?!acknowledged:acknowledged);
    if(quarantineTest)CHECK(quarantineNotice);
    if(noMemoryTest || essentialTest || dmaTest || leaseTest || linkLossTest || authTest || lightPwmFailureTest || prematureLosslessTest || losslessRequestFailureTest)CHECK(failureNotice);
    else CHECK(!failureNotice);
    CHECK(stopRequests==(stopTest?1u:0u));
    CHECK(losslessRequests==(jpegOnlyTest?0u:essentialTest && !authTest?2u:ackCount?1u:0u));
    if(losslessTest)CHECK(losslessPresented);
    if(mediaTest){CHECK(mediaStarts==1 && mediaStops && mediaStartedAt<1900 && ackCount==2 && audioFrameSaved);CHECK(mediaStartFailureTest?mediaCommands==0:mediaCommands==(microphoneTraceTest?127u:31u));
        if(!mediaStartFailureTest){DeviceSettings restored;CHECK(deviceStore.load(restored)==BlobResult::Ok);
            CHECK(restored.volume==(audioPreferencesTest?(audioPreferencesFailure?7:8):6));
            CHECK(restored.micDb==(audioPreferencesTest?(audioPreferencesFailure?3:4):1));
            CHECK(restored.outputDb==(audioPreferencesTest?(audioPreferencesFailure?5:6):11));
            CHECK(deviceMemory.writes==(audioPreferencesTest?4u:3u));
            if(audioPreferencesTest)CHECK(saveFailureNotice==audioPreferencesFailure);}}
    if(microphoneTraceTest)CHECK(MicrophoneTraceBuild && traceOnFrameSeen && traceOffFrameSeen);
    if(staleTest)CHECK(staleSnapshots==1);
    if(hudFeedbackTest) {CHECK(feedbackFnSeen);CHECK(feedbackControlAt);CHECK(feedbackPreciseSeen);CHECK(feedbackTypingQuiet);CHECK(inputSeen && inputReleased);}
    if(idleTest)CHECK(idleStatusSeen);
    if(preferencesTest) {
        DeviceSettings loaded;CHECK(deviceStore.load(loaded)==BlobResult::Ok && loaded.hudBrightness==3 && loaded.tftBrightness==7);
        CHECK(preferenceCommands==3 && deviceMemory.writes==3 && deviceMemory.commits==3);
        CHECK(loaded.quality==(saveFailureTest && !uncertainSaveTest?2:0) && loaded.fpsCap==(saveFailureTest && !uncertainSaveTest?2:3));
        CHECK(saveFailureNotice==saveFailureTest && saveFooterSeen);
        if(saveFailureTest)CHECK(saveFooterDifferent);
    }else if(lightsTest) {
        DeviceSettings loaded;CHECK(deviceStore.load(loaded)==BlobResult::Ok);
        if(lightPwmFailureTest)CHECK(lightPwmFailed && lightFailureNotice && deviceMemory.writes==1 && deviceMemory.commits==1 && ackCount==1);
        else {
            CHECK(tftLights==std::vector<unsigned>({179,204,230,255,230,204,179,153,128,102,77,51,26,0,51,51,0,51}));
            CHECK(hudLights.back()==60 && ackWhileDark && typedWhileDark && lightFrameSeen);
            // In the failed-save case, returning to the still-durable3/7
            // snapshot elides one write through the real store.
            CHECK(deviceMemory.writes==(lightSaveFailureTest?14u:15u) && deviceMemory.commits==deviceMemory.writes);
            CHECK(loaded.hudBrightness==(lightSaveFailureTest?3:2) && loaded.tftBrightness==(lightSaveFailureTest?7:2));
            CHECK(saveFailureNotice==lightSaveFailureTest);
        }
    }else if(!deviceRecoveryTest && !mediaTest)CHECK(!deviceMemory.writes && !deviceMemory.commits);
    if(scrollTest) {CHECK(initialRowSeen && scrolledRowSeen);CHECK(initialRow!=scrolledRow);}
    if(essentialTest) {
        CHECK(essentialFailed && attempts==2 && closedAttempts==2);
        if(authTest)CHECK(authenticationNotice && !secondTyping && ackCount==1);
        else CHECK(secondTyping && ackCount==3);
    }
    if(cancelTest || touchCancelTest || noMemoryTest || (authTest && !essentialTest))CHECK(ackCount==0 && desktopTransfers==0 && !inputSeen && localTransfersAfterRelease>0);
    else if(leaseTest)CHECK(ackCount==0 && releasedLeases==1 && releaseAttempts>=2 && localTransfersAfterRelease>0);
    else if(dmaTest)CHECK(ackCount==0 && releasedLeases==1 && dmaPolls && !inputSeen && localTransfersAfterRelease>0);
    else if(linkLossTest)CHECK(ackCount==1 && releasedLeases==1 && inputSeen && inputReleased && localTransfersAfterRelease>0);
    else if(lightPwmFailureTest || prematureLosslessTest || losslessRequestFailureTest)CHECK(releasedLeases==1 && localTransfersAfterRelease>0 && ackCount==(prematureLosslessTest?0u:1u));
    else if(!essentialTest) CHECK(ackCount==(oldQualityFrameTest?3u:2u) && releasedLeases==(oldQualityFrameTest?3u:2u) && inputSeen && inputReleased && hudWrites>0 && (quarantineTest || localTransfersAfterRelease>0));
#if CONFIG_CSOS_FPS_PROBE
    CHECK(probeExits==closedAttempts);
    if(preferencesTest)CHECK(probeSelects==2);
    if(idleTest)CHECK(probeSamples>=4 && probeRefusals>=5);
    if(cancelTest || noMemoryTest || dmaTest)CHECK(!probeSamples);
#endif
    std::printf("PASS actual application explicit desktop/image/input/HUD/cleanup composition (%s; controlled device worker/I/O)\n",argv[2]);
}
