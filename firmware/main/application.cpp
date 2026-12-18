#include "application.hpp"
#include "csos/access_storage.hpp"
#include "csos/board.hpp"
#include "csos/control_worker.hpp"
#include "csos/desktop_probe.hpp"
#include "csos/desktop_session.hpp"
#include "csos/desktop_audio.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/desktop_frame.hpp"
#include "csos/desktop_presentation.hpp"
#include "csos/device_storage.hpp"
#include "csos/device_resources.hpp"
#include "csos/usb_health_device.hpp"
#include "csos/admission_probe_device.hpp"
#include "csos/ui_automation_device.hpp"
#include "csos/fps_probe_device.hpp"
#include "csos/frame_trace_device.hpp"
#include "csos/ui_stall_trace_device.hpp"
#include "csos/input_telemetry_device.hpp"
#include "csos/storage_diagnostic.hpp"
#include "csos/calibration_storage.hpp"
#include "csos/calibration_setup.hpp"
#include "csos/remote_input.hpp"
#include "csos/external_devices.hpp"
#include "csos/local_application.hpp"
#include "csos/local_presenter.hpp"
#include "csos/wifi_setup_scan.hpp"
#include "csos/wifi_station.hpp"
#include "csos/wifi_storage.hpp"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include <memory>
#include <new>
#include <cstring>
#include <cstdio>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#if CONFIG_CSOS_BLE_TRIAL
#include "csos/ble_trial_device.hpp"
#endif
#include "csos/media_telemetry_hooks.hpp"
#include <type_traits>
#include <algorithm>

namespace {
using namespace csos;
// Local/desktop presenters share this strip across the fenced TFT handoff.
// Caller-owned lifetime includes an unknown outstanding DMA after any fault.
// Reuse the transport's existing16-row limit, as a partial draw buffer. No full
// framebuffer: fewer complete page raster passes and DMA submissions per view.
alignas(16) DMA_ATTR std::uint8_t wire[ExternalDisplay::MaxRegionBytes];
struct Application final : RemoteInputPort {
    enum class Fault { None,Memory,Display,Input,Image,Cleanup,Network,Light };
    static constexpr std::uint8_t fpsCaps[]{0,30,20,15,255};
    WifiProfiles profiles;
    AccessSettings access;
    DeviceSettings settings;
    DeviceRecovery deviceRecovery{deviceSettingsStorage(),settings};
    // New-record orientation1 identifies this native swapXY/mirrorXY landscape;
    // raw axes are fitted afresh, never borrowed from the old embedded map.
    CalibrationSetup calibration{calibrationStorage(),{320,240,1}};
    BlobResult deviceSave=BlobResult::Ok;
    HomeState home;
    SessionState session;
    NetworkRuntime network{wifiStation(),wifiScan(),wifiSettingsStorage(),profiles,home,session};
    WifiSetup wifi{wifiSettingsStorage(),profiles};
    WifiSetupScan scan{wifi,wifiScan()};
    AccessSetup accessSetup{accessSettingsStorage(),access};
    SessionNetworkSetup pending{network};
    LocalApplication localState{home,network,wifi,accessSetup,pending,CONFIG_CSOS_WSS_HOST,LocalRasterizer::guideTextWidth,MicrophoneTraceBuild,
#if CONFIG_CSOS_BLE_TRIAL
        true
#else
        false
#endif
    };
    ControlRuntime control{home,nativeControlPort(),access,CONFIG_CSOS_WSS_HOST};
    DiagnosticLog diagnostics;
    RemoteInput input{*this};
    TouchFilter touchFilter;
    bool desktopTouchEnabled=false;
    TouchFilter localTouchFilter;
    TouchTap localTap;
    std::uint32_t localTouchReadAt=0;
    LocalRasterizer rasterizer;
    // Single app-task snapshot: do not nest large view copies on its4KiB stack.
    LocalFrame displayedSnapshot{};
    LocalPresenter presenter{externalDisplay(),rasterizer,wire,sizeof wire};
    std::uint16_t hudPixels[240*6]{};
    HudPresenter hud{rasterizer,presentBoardHudStrip,hudPixels,240*6};
    PresentationSnapshot presentation{};
    bool presentationStarted=false;
    std::uint32_t presentationFrames=0,touchSequence=0;
    SessionToken token{};
    DesktopSessionSnapshot remote{};
    DesktopAudioSnapshot audio{};
    HudStatusView previousStatus{};
    bool statusValid=false;
    bool audioAsked=false;
    Fault fault=Fault::None;
    DesktopPresentationFault presentationFault=DesktopPresentationFault::None;
    bool failureShown=false;
    StationObservation observation{};
    std::uint32_t attemptLink=0,clockNow=0,frameId=0,frameAt=0,statusAt=0,frameCount=0;
    std::uint16_t ratio=0,fps=0;
    std::uint8_t zoomIndex=0,zoomCount=1;
    bool ownsTft=false,closing=false,appFinished=false;
    bool paint=true,stretch=false,cursor=true;
    bool externalDark=false;
    bool lightFailed=false;
    std::uint32_t lastPaint=0,shownContext=0;
    std::uint32_t calibrationReadAt=0;
    std::uint32_t calibrationConnectContext=0,calibrationConnectLink=0;
    std::array<std::uint32_t,4> hudSelection{};
    std::uint32_t selectedAt=0;
    std::uint64_t receivedBytes=0;
    std::uint32_t receiveSampleAt=0;
    float receiveKiBs=-1;
    bool receiveBaseline=false,videoSample=false;
    std::uint64_t controlDiagnosticSerial=0;
    std::uint64_t storageDiagnosticSerial=0;
    std::uint32_t accessFaultRevision=0,wifiScanFaultRequest=0,wifiSaveFaultRequest=0,wifiForgetFaultRequest=0;
    std::uint32_t automaticScanFaultRequest=0;
    NetworkChangeFault networkFault=NetworkChangeFault::None;
    bool inputFaultRecorded=false;
    std::uint8_t rejectedCommand=0;
    bool imageLossless=false;

    static std::uint32_t milliseconds(void*) { return static_cast<std::uint32_t>(esp_timer_get_time()/1000); }
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
    UiTraceContext traceContext() const {
        const auto controls=input.snapshot();
        UiTraceContext value;
        value.flags=std::uint32_t(controls.mode)|(std::uint32_t(controls.fn)<<1)|(std::uint32_t(controls.uppercase)<<2)|
            (std::uint32_t(controls.precise)<<3)|(std::uint32_t(controls.window)<<4)|(std::uint32_t(controls.drag)<<5)|
            (std::uint32_t(controls.pending)<<8)|(std::uint32_t(controls.held)<<16)|(std::uint32_t(localState.local())<<24);
        std::visit([&](const auto& view) {
            using View=std::decay_t<decltype(view)>;
            if constexpr(std::is_same_v<View,MenuView>){value.focus=1;value.page=unsigned(view.identity.page);value.item=view.position;}
            else if constexpr(std::is_same_v<View,WifiSetupView>){value.focus=2;value.page=unsigned(view.page);value.item=view.position;}
            else if constexpr(std::is_same_v<View,AccessView>){value.focus=3;value.page=unsigned(view.identity.page);value.item=unsigned(view.identity.field);}
            else if constexpr(std::is_same_v<View,GuideView>){value.focus=4;value.page=view.topic;value.item=view.part;}
            else if constexpr(std::is_same_v<View,DeviceRecoveryView>){value.focus=5;}
            else if constexpr(std::is_same_v<View,DiagnosticDocumentView>){value.focus=6;value.page=unsigned(view.kind);value.item=view.page;}
        },localState.frame(clockNow));
        return value;
    }
#endif
    void traceBoundary(UiTraceStep step) const {
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
        if(localState.inSession() && !closing)uiTrace(step,traceContext());
#else
        (void)step;
#endif
    }
    RemoteInputContext context() const override {
        return {localState.inSession(),localState.local() || calibration.active() || deviceRecovery.active(),localState.configurationOpen() || calibration.active() || deviceRecovery.active(),frameId!=0 && !closing,externalDark,frameId,
                remote.acceptance.capabilities,zoomIndex,zoomCount,stretch};
    }
    DesktopUplinkResult enqueue(std::uint8_t kind,const std::uint8_t* p,std::size_t n,std::uint32_t now) override {
        const auto result=queueDesktopCommand(remote.outbox,kind,p,n,now);
        if(result==DesktopOutboxResult::Queued && kind=='D')inputTelemetryTouchQueued(now,p,n);
        if(result!=DesktopOutboxResult::Queued)rejectedCommand=kind;
        switch(result) {
        case DesktopOutboxResult::Queued:return DesktopUplinkResult::Queued;
        case DesktopOutboxResult::Busy:return DesktopUplinkResult::Busy;
        case DesktopOutboxResult::Invalid:return DesktopUplinkResult::Invalid;
        default:return DesktopUplinkResult::Fault;
        }
    }
    const char* homeFeedback=nullptr;
    void showLocalStatus(const char* title,const char* detail) {
        hud.invalidatePixels();statusValid=false;csos::showBoardStatus(title,detail);
    }
    void local(const LocalKey& key) override {
        if(closing)return;
        if(deviceRecovery.active()) {
            const auto& shown=displayed();const auto* view=std::get_if<DeviceRecoveryView>(&shown);
            const auto before=deviceRecovery.view();
            deviceRecovery.accept(key,view?*view:DeviceRecoveryView{});deviceSave=deviceRecovery.result();
            if(view && key.event.edge==KeyEdge::Down && key.event.key==Key::Enter && !key.control && !key.alt &&
               view->revision==before.revision && (deviceRecovery.view().revision!=before.revision || !deviceRecovery.active()))recordStorage(deviceSave);
            paint=true;return;
        }
        if(calibration.active()) {
            const auto* shown=presenter.presentedCalibration();
            const auto before=calibration.view();
            const auto outcome=calibration.accept(key,shown?*shown:CalibrationView{});
            if(shown && shown->revision==before.revision && key.event.edge==KeyEdge::Down && key.event.key==Key::Enter && !key.control && !key.alt &&
               !before.offer && before.pen.stage==PenCalibrationStage::Review && (before.storage!=BlobResult::Corrupt || before.replaceDamaged))recordStorage(calibration.view().storage);
            if(outcome==CalibrationOutcome::Home) {
                homeFeedback=calibration.view().pen.stage==PenCalibrationStage::Saved?
                    "Touch calibration saved":"New calibration not saved";
                showLocalStatus("CS OS: Home",homeFeedback);
            }
            if(outcome==CalibrationOutcome::OpenDesktop && home.context()==calibrationConnectContext &&
               observation.link==calibrationConnectLink)openDesktop(clockNow,true);
            paint=true;return;
        }
        if(token.attempt && !localState.inSession()) {
            if(key.event.edge==KeyEdge::Down && (key.event.key==Key::Option || key.event.key==Key::Grave)) closeDesktop();
            return;
        }
        if(key.event.edge==KeyEdge::Down)homeFeedback=nullptr;
        const auto& shown=displayed();
        const auto result=localState.accept(key,shown,clockNow);dispatch(result.request,clockNow);paint=true;
    }
    void gesture(ControlGesture::Action action) override {
        if(closing || calibration.active() || deviceRecovery.active())return;
        if(token.attempt && !localState.inSession()) return;
        localState.gesture(action);paint=true;
    }
    const LocalFrame& displayed() {
        const auto select=[&](const auto* view) {
            if(!view)return false;
            displayedSnapshot=*view;return true;
        };
        if(localState.inSession()) {
            if(select(hud.presentedDeviceRecovery()) || select(hud.presented()) || select(hud.presentedSetup()) ||
               select(hud.presentedAccess()) || select(hud.presentedGuide()) || select(hud.presentedDiagnostic()))return displayedSnapshot;
        }else {
            if(select(presenter.presentedDeviceRecovery()) || select(presenter.presentedHome()) || select(presenter.presentedMenu()) ||
               select(presenter.presentedSetup()) || select(presenter.presentedAccess()) || select(presenter.presentedGuide()) ||
               select(presenter.presentedDiagnostic()))return displayedSnapshot;
        }
        displayedSnapshot=std::monostate{};return displayedSnapshot;
    }
    LocalFrame panelFrame(std::uint32_t now) const {
        if(!token.attempt)return localFrame(now);
        auto view=homeView(home,now,network.networkName(),HomeFocus::Primary);
        view.phase=closing?HomePhase::ClosingDesktop:remote.phase==DesktopWorkerPhase::Authenticating?HomePhase::AuthenticatingDesktop:HomePhase::ConnectingDesktop;
        view.primary=HomeAction::CancelDesktop;view.primaryEnabled=!closing;view.manageEnabled=false;
        return view;
    }
#if CONFIG_CSOS_UI_AUTOMATION
    UiAutomationSnapshot automationSnapshot() {
        UiAutomationSnapshot out;
        out.revision=localState.inSession()?hud.presentedRevision():presenter.presentedRevision();
        if(calibration.active()) {
            if(const auto* view=presenter.presentedCalibration()) {
                out.type=8;out.page=view->offer?0:unsigned(view->pen.stage)+1;
                out.item=view->offer?unsigned(view->skipSelected):view->pen.position;
                out.part=view->pen.total;out.revision=view->revision;
            }
            return out;
        }
        const auto& frame=displayed();out.type=unsigned(frame.index());
        std::visit([&](const auto& view) {
            using View=std::decay_t<decltype(view)>;
            if constexpr(std::is_same_v<View,HomeView>){out.page=unsigned(view.phase);out.item=unsigned(view.focus);out.part=unsigned(view.primary);}
            else if constexpr(std::is_same_v<View,MenuView>){out.page=unsigned(view.identity.page);out.item=view.position;out.part=view.total;}
            else if constexpr(std::is_same_v<View,WifiSetupView>){out.page=unsigned(view.page);out.item=view.position;out.part=view.total;}
            else if constexpr(std::is_same_v<View,AccessView>){out.page=unsigned(view.identity.page);out.item=unsigned(view.identity.field);}
            else if constexpr(std::is_same_v<View,GuideView>){out.page=view.topic;out.item=view.part;out.part=view.parts;}
            else if constexpr(std::is_same_v<View,DiagnosticDocumentView>){out.page=unsigned(view.kind);out.item=view.page;out.part=view.pages;}
        },frame);
        if(!out.type && localState.inSession() && !localState.local())out.type=9;
        return out;
    }
#endif
    // Keep disjoint view/snapshot temporaries out of tick's persistent frame.
    // At -O2 their inlining overflowed the4KiB app stack even during Home.
    NOINLINE_ATTR bool localPanelTouch(std::uint32_t now) {
        AffineCalibration map;
        if(localState.inSession() || ownsTft || calibration.active() || deviceRecovery.active() || closing || !calibration.map(map)) {
            localTouchFilter.reset();localTap.cancel();return true;
        }
        const auto& shown=displayed();const auto owner=localTouchOwner(shown,home.context(),token);
        if(!owner || owner!=localTouchOwner(panelFrame(now),home.context(),token)) {
            localTouchFilter.reset();localTap.cancel();return true;
        }
        if(now-localTouchReadAt<20)return true;
        RawTouch raw;const auto read=externalDisplay().readTouch(raw);
        if(read==DisplayResult::Busy)return true;
        localTouchReadAt=now;
        if(read==DisplayResult::Invalid)return true;
        if(read!=DisplayResult::Ok) {
            if(token.attempt){failDesktop(Fault::Display);return true;}
            showLocalStatus("CS OS: touch failed","Touch read failed.");return false;
        }
        int x=0,y=0;
        if(localTap.sample(localTouchFilter.sample(raw,map),owner,home.context(),x,y)) {
            if(token.attempt) {
                HomeFocus hit;const auto* view=std::get_if<HomeView>(&shown);
                if(view && view->primary==HomeAction::CancelDesktop && view->primaryEnabled && homeHit(x,y,hit) && hit==HomeFocus::Primary)closeDesktop();
            }else {
                const auto result=localState.tap(x,y,shown,now);dispatch(result.request,now);paint=paint || result.consumed;
            }
        }
        return true;
    }
    LocalFrame localFrame(std::uint32_t now) const {
        if(deviceRecovery.active())return deviceRecovery.view(localState.inSession());
        auto frame=localState.frame(now);
        if(homeFeedback)if(auto* homeView=std::get_if<HomeView>(&frame))
            std::strncpy(homeView->notice,homeFeedback,sizeof homeView->notice-1);
        if(auto* view=std::get_if<MenuView>(&frame)) {
            applyAudioMenuStatus(*view,{audio.healthy,audio.negotiated,audio.captureActive,audio.hostReady,
                audio.volume,audio.micDb,audio.outputDb,audio.error});
            applyDeviceMenuStatus(*view,{settings,deviceSave!=BlobResult::Ok,lightFailed,
                externalDark,frameId!=0,cursor});
        }
        return frame;
    }
    void dispatch(const LocalRequest& request,std::uint32_t now) {
        if(const auto* intent=std::get_if<HomeIntent>(&request)) {
            if(!intent->requested || intent->context!=home.context()) return;
            switch(intent->action) {
            case HomeAction::CheckStatus: control.retry(now); network.retry(); break;
            case HomeAction::StartCodespace: control.request(ControlOperation::Start,now,network.networkName()); break;
            case HomeAction::ConnectDesktop:
                if(calibration.requestConnect()) {
                    calibrationConnectContext=intent->context;calibrationConnectLink=observation.link;
                    showLocalStatus(calibrationText(CalibrationText::Title),calibrationText(CalibrationText::Intro));
                }
                else openDesktop(now);
                break;
            default: break;
            }
        } else if(const auto* command=std::get_if<LocalCommand>(&request)) {
            switch(command->action) {
            case LocalAction::Calibrate:
                if(!token.attempt && !localState.inSession() && calibration.beginManual()) {
                    showLocalStatus(calibrationText(CalibrationText::Title),calibrationText(CalibrationText::Manual));paint=true;
                }
                break;
            case LocalAction::TftBrightness:case LocalAction::HudBrightness: {
                if(command->adjustment==Adjustment::None)break;
                auto& value=command->action==LocalAction::TftBrightness?settings.tftBrightness:settings.hudBrightness;
                const auto next=std::uint8_t(std::clamp(int(value)+int(command->adjustment),1,10));
                if(next==value)break;
                value=next;if(command->action==LocalAction::TftBrightness)externalDark=false;
                if(!applyBrightness()){failDisplayLight();break;}
                persistDeviceSettings();break;
            }
            case LocalAction::BlankTft:
                externalDark=!externalDark;
                if(!applyBrightness())failDisplayLight();
                break;
            case LocalAction::CheckStatus: control.retry(now); network.retry(); break;
            case LocalAction::StartCodespace: control.request(ControlOperation::Start,now,network.networkName()); break;
            case LocalAction::StopCodespace:
                if(command->confirmed && control.queueStop(now,network.networkName(),command->context,token) && token.attempt) closeDesktop();
                break;
            case LocalAction::Disconnect:if(command->confirmed) closeDesktop();break;
            case LocalAction::SuperTap:input.superKey(false,now);break;
            case LocalAction::SuperNext:input.superKey(true,now);break;
            case LocalAction::Quality:settings.quality=(settings.quality+1)%3;sendSetting('Q',settings.quality,now);persistDeviceSettings();break;
            case LocalAction::Fps: {
                settings.fpsCap=(settings.fpsCap+1)%5;sendSetting('L',fpsCaps[settings.fpsCap],now);persistDeviceSettings();break;
            }
            case LocalAction::Cursor:sendSetting('C',!cursor,now);break;
            case LocalAction::Monitor:if(enqueue('N',nullptr,0,now)!=DesktopUplinkResult::Queued)failDesktop(Fault::Input);break;
            case LocalAction::Refresh:if(enqueue('R',nullptr,0,now)!=DesktopUplinkResult::Queued)failDesktop(Fault::Input);break;
            case LocalAction::SetPlayback:requestDesktopAudio(remote.outbox,DesktopAudioCommand::Playback,command->value);break;
            case LocalAction::SetCapture:requestDesktopAudio(remote.outbox,DesktopAudioCommand::Capture,command->value);break;
            case LocalAction::SetMicrophoneTrace:requestDesktopAudio(remote.outbox,DesktopAudioCommand::Trace,command->value);break;
#if CONFIG_CSOS_BLE_TRIAL
            case LocalAction::BleTrialStart:case LocalAction::BleTrialScan:case LocalAction::BleTrialStop:
                if(command->context==home.context() && localState.inSession() && frameId!=0 &&
                   remote.phase==DesktopWorkerPhase::Streaming && !closing)
                    requestBleTrialDevice(command->action==LocalAction::BleTrialStart?BleTrialCommand::Start:
                        command->action==LocalAction::BleTrialScan?BleTrialCommand::Scan:BleTrialCommand::Stop,token);
                break;
#endif
            case LocalAction::Volume:adjustAudioLevel(DesktopAudioCommand::Volume,int(command->adjustment));break;
            case LocalAction::MicGain:adjustAudioLevel(DesktopAudioCommand::MicGain,int(command->adjustment));break;
            case LocalAction::OutputGain:adjustAudioLevel(DesktopAudioCommand::OutputGain,int(command->adjustment));break;
            default:
                // Unexpected actions retain visible failure; never report success.
                showLocalStatus("CS OS: action unavailable","Not available in this build.");
                ESP_LOGW("csos_app","unbound_action=%u",static_cast<unsigned>(command->action));
                break;
            }
        }
    }
    void sendSetting(std::uint8_t kind,std::uint8_t value,std::uint32_t now) {
        if(enqueue(kind,&value,1,now)!=DesktopUplinkResult::Queued)failDesktop(Fault::Input);
        else if(kind=='L')fpsProbeSelect(value);
    }
    void adjustAudioLevel(DesktopAudioCommand command,int adjustment) {
        if(!requestDesktopAudio(remote.outbox,command,adjustment))return;
        const auto levels=desktopAudioSnapshot(remote.outbox);
        if(settings.volume==levels.volume && settings.micDb==levels.micDb && settings.outputDb==levels.outputDb)return;
        settings.volume=levels.volume;settings.micDb=levels.micDb;settings.outputDb=levels.outputDb;
        persistDeviceSettings();
    }
    void persistDeviceSettings() {
        const auto saveAt=mediaNow();
        deviceSave=deviceRecovery.save();
        mediaSettingsSave(mediaNow()-saveAt,unsigned(deviceSave));
        recordStorage(deviceSave);
        if(deviceSave!=BlobResult::Ok && !deviceRecovery.active()) {
            showLocalStatus("CS OS: settings save failed","Applied; save not verified.");
            ESP_LOGE("csos_app","device_settings_save=%u",unsigned(deviceSave));
        }
    }
    void recordStorage(BlobResult result) {
        if(recordNativeStorage())return;
        DiagnosticFault cause;
        switch(result) {
        case BlobResult::Corrupt:case BlobResult::Incompatible:cause=DiagnosticFault::StorageRead;break;
        case BlobResult::Io:case BlobResult::NoMemory:cause=DiagnosticFault::StorageIo;break;
        case BlobResult::WriteFailed:cause=DiagnosticFault::StorageWrite;break;
        case BlobResult::CommitFailed:cause=DiagnosticFault::StorageCommit;break;
        case BlobResult::VerifyFailed:cause=DiagnosticFault::StorageVerify;break;
        default:return;
        }
        diagnostics.fault(DiagnosticArea::Storage,cause,static_cast<int>(result),clockNow,token);
    }
    bool recordNativeStorage() {
        const auto failure=storageDiagnostic();
        if(failure.serial==storageDiagnosticSerial)return false;
        storageDiagnosticSerial=failure.serial;
        diagnostics.fault(DiagnosticArea::Storage,failure.cause,failure.nativeError,failure.atMs,token);
        return true;
    }
    NOINLINE_ATTR void recordLocalFailures(std::uint32_t now) {
        const bool sdkStorageFailure=recordNativeStorage();
        const auto matched=control.diagnostic();
        if(matched.serial!=controlDiagnosticSerial){controlDiagnosticSerial=matched.serial;diagnostics.control(matched,now);}
        const auto& change=network.change();
        if(change.fault()!=networkFault) {
            networkFault=change.fault();
            if(networkFault!=NetworkChangeFault::None) {
                const bool restore=networkFault==NetworkChangeFault::RestoreStartRejected || networkFault==NetworkChangeFault::RestoreFailed || networkFault==NetworkChangeFault::RestoreTimeout;
                diagnostics.fault(DiagnosticArea::Wifi,restore?DiagnosticFault::WifiRestore:DiagnosticFault::WifiAssociation,
                    static_cast<int>(networkFault),now,{home.context(),change.attempt()},DiagnosticSeverity::Error,restore);
            }
        }
        if(change.saveState()==NetworkSaveState::Failed && change.attempt()!=wifiSaveFaultRequest) {
            wifiSaveFaultRequest=change.attempt();if(!sdkStorageFailure)recordStorage(change.saveResult());
        }
        if(wifi.notice()==WifiSetupNotice::ScanFailed && wifi.scanRequest()!=wifiScanFaultRequest) {
            wifiScanFaultRequest=wifi.scanRequest();diagnostics.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiScan,0,now,{home.context(),wifi.scanRequest()});
        }
        if(network.failedScanRequest()!=automaticScanFaultRequest) {
            automaticScanFaultRequest=network.failedScanRequest();
            diagnostics.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiScan,0,now,{home.context(),automaticScanFaultRequest});
        }
        if(wifi.notice()==WifiSetupNotice::SaveFailed && wifi.forgetRequest()!=wifiForgetFaultRequest) {
            wifiForgetFaultRequest=wifi.forgetRequest();if(!sdkStorageFailure)recordStorage(wifi.saveResult());
        }
        if(accessSetup.outcome()==AccessOutcome::SaveFailed || accessSetup.outcome()==AccessOutcome::HostMismatch) {
            const auto view=accessSetup.view();
            if(view.identity.page==AccessPage::Result && view.identity.revision!=accessFaultRevision) {
                accessFaultRevision=view.identity.revision;
                if(view.outcome==AccessOutcome::SaveFailed){if(!sdkStorageFailure)recordStorage(accessSetup.saveResult());}
                else diagnostics.fault(DiagnosticArea::Cloud,DiagnosticFault::CloudIdentity,0,now);
            }
        }
    }
    bool applyBrightness() {
        lightFailed=!setBoardBrightness(std::uint8_t(40+settings.hudBrightness*10)) ||
            externalDisplay().setBrightness(externalDark?0:std::uint8_t((settings.tftBrightness*255+5)/10))!=DisplayResult::Ok;
        return !lightFailed;
    }
    void failDisplayLight() {
        showLocalStatus("CS OS: display light failed","Display light control failed.");
        ESP_LOGE("csos_app","display_light_failed hud=%u tft=%u dark=%u",unsigned(settings.hudBrightness),unsigned(settings.tftBrightness),unsigned(externalDark));
        if(token.attempt)failDesktop(Fault::Light);
    }
    void openDesktop(std::uint32_t now,bool retainedConnect=false) {
        // A calibration offer can outlive the Home probe. Retain only its
        // explicit same-context/link request; the actual session still performs
        // TLS/service/PIN/negotiation and first-frame checks before becoming active.
        if(token.attempt || control.busy() || (!retainedConnect && !home.canConnect(now)) || observation.phase!=StationPhase::Online || !observation.link) return;
        const auto available=desktopSessionSnapshot();
        if(!available.initialized || available.phase!=DesktopWorkerPhase::Idle)return;
        token=session.begin();attemptLink=observation.link;closing=appFinished=false;audioAsked=false;audio={};
        fault=Fault::None;presentationFault=DesktopPresentationFault::None;failureShown=false;
        receiveBaseline=videoSample=false;receivedBytes=0;receiveSampleAt=0;receiveKiBs=-1;
        inputFaultRecorded=false;rejectedCommand=0;
        observeDesktopSession(token,true,attemptLink);
        DesktopSessionJob job;job.token=token;job.link=attemptLink;job.access=access;job.capabilities=DesktopJpeg|DesktopInput|DesktopPan|DesktopLossless|DesktopPackedLossless|DesktopDuplex|DesktopImageAdmission;
        AffineCalibration map;if(calibration.map(map))job.capabilities|=DesktopTouch;
        if(!submitDesktopSession(job)) {
            session.failed(token);remote=available;reportDesktopFailure(false);token={};
            home.observeDesktop(DesktopPhase::Unavailable,now,home.context());
        }else {frameTraceUiReset();uiTraceReset();}
        paint=true;
    }
    void failDesktop(Fault reason) {
        if(fault==Fault::None)fault=reason;
        if(reason==Fault::Input)recordInputFailure();
        if(reason==Fault::Memory)diagnostics.fault(DiagnosticArea::Boot,DiagnosticFault::BootVideo,0,clockNow,token);
        if(presentationFault==DesktopPresentationFault::None)presentationFault=presentation.detail;
        closeDesktop();
    }
    void recordInputFailure() {
        if(!inputFaultRecorded){inputFaultRecorded=true;diagnostics.fault(DiagnosticArea::Input,DiagnosticFault::InputQueue,rejectedCommand,clockNow,token);}
    }
    void reportDesktopFailure(bool quarantined) {
        if(failureShown)return;
        diagnostics.session(sessionExit(),clockNow,token);
        const char* detail=quarantined?"Session cleanup could not be verified.":
            fault==Fault::Memory?"Not enough video memory.":fault==Fault::Display?"Display transfer failed.":
            fault==Fault::Light?"Display light control failed.":
            fault==Fault::Input?"Input could not be queued.":fault==Fault::Image?"Video presentation failed.":
            fault==Fault::Cleanup?"Image ownership could not be released.":fault==Fault::Network?"Network connection lost.":
            remote.fault==DesktopSessionFault::Authentication?"Desktop authentication failed.":"Desktop connection failed.";
        showLocalStatus(quarantined?"CS OS: cleanup incomplete":"CS OS: desktop failed",detail);
        ESP_LOGE("csos_app","desktop_failure context=%lu attempt=%lu wire=%lu app=%u worker=%u presentation=%u transport=%u handshake=%u receive=%u quarantined=%u",
            static_cast<unsigned long>(token.context),static_cast<unsigned long>(token.attempt),static_cast<unsigned long>(remote.session),
            unsigned(fault),unsigned(remote.fault),unsigned(presentationFault),unsigned(remote.transport.fault),unsigned(remote.handshake),unsigned(remote.receive),unsigned(quarantined));
        failureShown=true;
    }
    DiagnosticExit sessionExit() const {
        const auto& transport=remote.transportCause.fault!=DesktopTransportFault::None?remote.transportCause:remote.transport;
        switch(fault) {
        case Fault::Memory:return DiagnosticExit::Memory;
        case Fault::Display:return DiagnosticExit::Display;
        case Fault::Input:return DiagnosticExit::TransmitQueue;
        case Fault::Cleanup:return DiagnosticExit::Cleanup;
        case Fault::Network:return DiagnosticExit::ConnectionLost;
        case Fault::Light:return DiagnosticExit::DisplayLight;
        case Fault::Image:
            if(presentationFault==DesktopPresentationFault::Decode)return imageLossless?DiagnosticExit::Lossless:DiagnosticExit::Jpeg;
            if(presentationFault==DesktopPresentationFault::Transfer)return DiagnosticExit::Display;
            if(presentationFault==DesktopPresentationFault::Ack)return DiagnosticExit::TransmitQueue;
            return DiagnosticExit::Protocol;
        default:break;
        }
        switch(remote.firstFault!=DesktopSessionFault::None?remote.firstFault:remote.fault) {
        case DesktopSessionFault::Cleanup:return DiagnosticExit::Cleanup;
        case DesktopSessionFault::NoMemory:return DiagnosticExit::Memory;
        case DesktopSessionFault::Authentication:
            return remote.handshake==DesktopHandshakeFault::PinRejected?DiagnosticExit::PinRejected:DiagnosticExit::Authentication;
        case DesktopSessionFault::ReceiveTimeout:return DiagnosticExit::ReceiveIdle;
        case DesktopSessionFault::Receive:
            if(remote.receive==DesktopReceiveFault::BackpressureTimeout)return DiagnosticExit::ReceiveSlot;
            if(remote.receive==DesktopReceiveFault::Sink)return DiagnosticExit::ReceiveQueue;
            if(remote.receive==DesktopReceiveFault::Cleanup)return DiagnosticExit::Cleanup;
            return DiagnosticExit::Protocol;
        case DesktopSessionFault::Transmit:return transport.fault==DesktopTransportFault::Write?DiagnosticExit::TransmitWrite:DiagnosticExit::TransmitQueue;
        case DesktopSessionFault::Peer:return remote.goodbye==4?DiagnosticExit::Replaced:DiagnosticExit::ServerClosed;
        case DesktopSessionFault::Cancelled:return DiagnosticExit::User;
        case DesktopSessionFault::Transport:
            if(transport.fault==DesktopTransportFault::Protocol)return DiagnosticExit::WebSocketProtocol;
            if(transport.fault==DesktopTransportFault::Backpressure)return DiagnosticExit::ReceiveQueue;
            if(transport.fault==DesktopTransportFault::Cleanup)return DiagnosticExit::Cleanup;
            if(transport.fault==DesktopTransportFault::Tls || transport.fault==DesktopTransportFault::Unauthorized || transport.fault==DesktopTransportFault::Forbidden)return DiagnosticExit::Authentication;
            if(transport.fault==DesktopTransportFault::Allocation)return DiagnosticExit::Memory;
            return DiagnosticExit::ConnectionLost;
        default:return DiagnosticExit::SessionStart;
        }
    }
    void closeDesktop() {
        if(!token.attempt || closing)return;
        inputTelemetryEnd();
        // Releases still copy before worker seals its outbox.
        if(localState.inSession() && !input.cancel(milliseconds(nullptr)) && fault==Fault::None){fault=Fault::Input;recordInputFailure();}
        requestDesktopAudioStop(remote.outbox);
        if(presentationStarted)stopDesktopPresentation(token);
        closing=true;session.requestClose(token);requestDesktopClose(token);paint=true;
    }
    void desktopTouch(std::uint32_t now) {
        const auto facts=context();const auto controls=input.snapshot();
        AffineCalibration map;
        if(!facts.inSession || !facts.ready || facts.local || facts.dark || controls.window || controls.drag ||
           !(facts.capabilities&DesktopTouch) || !calibration.map(map)) {
            if(presentationStarted)configureDesktopPresentation(token,{false});
            desktopTouchEnabled=false;touchSequence=presentation.touchSequence;
            touchFilter.reset();input.contact({},now);return;
        }
        configureDesktopPresentation(token,{true});
        if(!desktopTouchEnabled){desktopTouchEnabled=true;touchSequence=presentation.touchSequence;return;}
        if(presentation.touchSequence==touchSequence || presentation.touchFrame!=frameId)return;
        touchSequence=presentation.touchSequence;
        const auto read=presentation.touchResult;
        if(read==DisplayResult::Invalid){inputTelemetryTouchReadFault();return;}
        if(read!=DisplayResult::Ok){inputTelemetryTouchReadFault();return;}
        const auto point=touchFilter.sample(presentation.touch,map,presentation.touchAt);
        if(point.down && !point.pending)inputTelemetryTouchSample();
        input.contact(point,now);
    }
    NOINLINE_ATTR bool desktopTick(std::uint32_t now) {
        if(!token.attempt)return true;
        const bool validLink=observation.phase==StationPhase::Online && observation.link==attemptLink && session.phase()!=SessionPhase::Failed;
        observeDesktopSession(token,validLink,observation.link);
        const auto snapshot=desktopSessionSnapshot();
        if(snapshot.token.context!=token.context || snapshot.token.attempt!=token.attempt)return true;
        remote=snapshot;
        if(remote.receiveSampled && remote.phase==DesktopWorkerPhase::Streaming) {
            const auto elapsed=remote.receiveSampleAt-receiveSampleAt;
            if(!receiveBaseline || remote.receivedBytes<receivedBytes || elapsed>0x7fffffffu) {
                receiveBaseline=true;receivedBytes=remote.receivedBytes;receiveSampleAt=remote.receiveSampleAt;receiveKiBs=-1;
            }else if(elapsed>=1000u) {
                receiveKiBs=float(double(remote.receivedBytes-receivedBytes)*1000.0/(1024.0*elapsed));
                receivedBytes=remote.receivedBytes;receiveSampleAt=remote.receiveSampleAt;
            }
        }
        if(!validLink)failDesktop(Fault::Network);
        if(remote.phase==DesktopWorkerPhase::Closing || remote.phase==DesktopWorkerPhase::Released || remote.phase==DesktopWorkerPhase::Quarantined)closeDesktop();
        if(closing) {
            if(!appFinished) {
                if(presentationStarted) {
                    presentation=desktopPresentationSnapshot(token);
                    while(presentationFrames<presentation.frames){++presentationFrames;fpsProbeFrame();}
                    if(presentation.phase!=PresentationPhase::Released)return true;
                }else if(externalDisplay().pollCompletion()!=DisplayResult::Ok)return true;
                input.sessionStopped();touchFilter.reset();desktopTouchEnabled=false;
                appFinished=finishDesktopClose(token);
            }
            remote=desktopSessionSnapshot();
            if(remote.phase==DesktopWorkerPhase::Quarantined)return true;
            if(appFinished && remote.phase==DesktopWorkerPhase::Released) {
                if(fault!=Fault::None || (remote.fault!=DesktopSessionFault::None && remote.fault!=DesktopSessionFault::Cancelled))reportDesktopFailure(false);
                const auto ended=token;
                if(!acknowledgeDesktopRelease(ended))return false;
                fpsProbeExit();
                frameTraceDump();
                session.requestClose(ended);session.closed(ended);
                if(localState.inSession() && !localState.sessionReleased(ended))return false;
                deviceRecovery.cancel();
                control.sessionReleased(ended);
                // A confirmed Stop carries this same cleanup identity and
                // still requires a fresh host status. Do not expire it merely
                // because normal desktop teardown invalidates cached readiness.
                if(control.stopQueued())home.observeDesktop(DesktopPhase::Unavailable,now,home.context());
                else home.invalidate();
                if(externalDark){externalDark=false;if(!applyBrightness()){failDisplayLight();return false;}}
                if(ownsTft && !presenter.resume())return false;
                token={};remote={};presentation={};presentationStarted=false;ownsTft=closing=appFinished=false;frameId=0;paint=true;
            }
            return true;
        }
        if(remote.phase!=DesktopWorkerPhase::Streaming)return true;
        if(!ownsTft) {
            const auto stopped=presenter.suspend();
            if(stopped==DisplayResult::Busy)return true;
            if(stopped!=DisplayResult::Ok){failDesktop(Fault::Display);return true;}
            ownsTft=true;
            session.transportConnected(token);session.authenticated(token);session.negotiated(token);
            frameId=0;frameCount=presentationFrames=touchSequence=0;frameAt=now;fps=ratio=0;
            zoomIndex=0;zoomCount=1;stretch=false;
            PresentationJob job;job.token=token;job.context={remote.session,remote.acceptance.capabilities};job.outbox=remote.outbox;
            job.borrowedBand={wire,sizeof wire};
            sendSetting('Q',settings.quality,now);sendSetting('L',fpsCaps[settings.fpsCap],now);
            if(closing)return true;
            presentationStarted=startDesktopPresentation(job);
            if(!presentationStarted){failDesktop(Fault::Memory);return true;}
        }
        presentation=desktopPresentationSnapshot(token);
        if(presentation.fault!=PresentationFault::None) {
            while(presentationFrames<presentation.frames){++presentationFrames;fpsProbeFrame();}
            imageLossless=presentation.imageLossless;presentationFault=presentation.detail;
            const auto reason=presentation.fault==PresentationFault::Memory?Fault::Memory:
                presentation.fault==PresentationFault::Display?Fault::Display:
                presentation.fault==PresentationFault::Cleanup?Fault::Cleanup:
                presentation.fault==PresentationFault::Input?Fault::Input:Fault::Image;
            failDesktop(reason);return true;
        }
        if(presentation.phase!=PresentationPhase::Active)return true;
        if(!localState.inSession()) {
            if(!localState.sessionAcquired(token)){closeDesktop();return true;}
            input.sessionStarted();inputTelemetryBegin(now);touchFilter.reset();paint=true;
        }
        if(presentation.frames!=presentationFrames) {
            frameId=presentation.frame;const auto& info=presentation.frameInfo;
            ratio=std::uint16_t(info[DesktopFrameRatio])|std::uint16_t(info[DesktopFrameRatio+1])<<8;zoomIndex=info[DesktopFrameZoom];zoomCount=info[DesktopFrameZoomCount];
            stretch=(info[DesktopFrameFlags]&DesktopFrameStretched)!=0;cursor=(info[DesktopFrameFlags]&DesktopFrameCursorHidden)==0;
            if(!session.imagePresented(token)){failDesktop(Fault::Image);return true;}
            const auto count=presentation.frames-presentationFrames;frameCount+=count;
            for(std::uint32_t i=0;i<count;++i)fpsProbeFrame();
            presentationFrames=presentation.frames;
            if(!audioAsked && (info[DesktopFrameFlags]&desktopFrameDuplexFlag)) {
                audioAsked=true;
                if(!startDesktopAudio({remote.session,remote.acceptance.capabilities},remote.outbox,
                    settings.volume,settings.micDb,settings.outputDb))ESP_LOGW("csos_app","audio_start_failed");
            }
        }
        if(frameId && !closing)fpsProbeSample();
        // Source statistics advance on elapsed time even on an idle desktop.
        if(now-frameAt>=1000){fps=std::uint16_t(frameCount*1000/(now-frameAt));frameCount=0;frameAt=now;videoSample=true;}
        return true;
    }
    bool tick(std::uint32_t now) {
        clockNow=now;const bool wasOnline=home.online();
        const bool expectedStop=network.change().phase()!=NetworkChangePhase::Idle;
        observation=wifiStationObservation();
        network.tick(observation,now);scan.tick(now);localState.tick(now);
        if(wasOnline && !home.online() && !expectedStop)diagnostics.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,0,now,token,DiagnosticSeverity::Warning);
        observeControlContext(home.context(),observation);
        const bool paused=token.attempt || calibration.active() || deviceRecovery.active() || localState.configurationOpen() || network.phase()==NetworkRuntimePhase::Changing;
        control.tick(now,paused,localState.inSession());
        recordLocalFailures(now);
        localState.setControlState(control.busy(),home.canStart(now),control.canOfferStop());
        traceBoundary(UiTraceStep::Cycle);traceBoundary(UiTraceStep::ReceiveBegin);
        const bool desktopRunning=desktopTick(now);
#if CONFIG_CSOS_BLE_TRIAL
        serviceBleTrialDevice(token,desktopRunning && localState.inSession() && frameId!=0 && remote.phase==DesktopWorkerPhase::Streaming && !closing);
        localState.setBleTrialState(bleTrialDeviceStatus());
#endif
        if(!desktopRunning)return false;
        traceBoundary(UiTraceStep::ReceiveEnd);
        // The release acknowledgement ends all App access to the audio owner,
        // including observers. Keep only the copied status during teardown.
        if(!token.attempt)audio={};
        else if(!appFinished)audio=desktopAudioSnapshot(remote.outbox);
        if(audio.fault==DesktopAudioFault::Memory)diagnostics.fault(DiagnosticArea::Boot,DiagnosticFault::BootAudio,0,now,token);
        localState.setMediaWanted(audio.playbackWanted,audio.captureWanted);
#if CONFIG_CSOS_MICROPHONE_TRACE
        localState.setMicrophoneTraceState(audio.captureActive,audio.traceWanted);
#endif
#if CONFIG_CSOS_USB_HEALTH
        // Observe retained cleanup faults too, before their early return.
        UsbHealthSnapshot health;
        health.context=home.context();health.attempt=token.attempt;
        health.phase=static_cast<std::uint8_t>(remote.phase);
        health.ready=frameId!=0 && !closing;
        health.fps=videoSample?int(fps):-1;
        health.presentationStackFree=presentationStarted?presentation.stackFreeBytes:-1;
        health.rssi=home.online()?observation.rssi:-128;
        health.audioFault=static_cast<std::uint8_t>(audio.fault);
        health.playbackDrops=audio.playbackDrops;health.captureDrops=audio.captureDrops;
        health.qualityRequested=settings.quality;health.fpsCapRequested=fpsCaps[settings.fpsCap];
        health.receiveSampled=token.attempt && remote.receiveSampled;
        health.receivedBytes=remote.receivedBytes;
        usbHealthSample(now,health);
        sampleAdmissionProbe(now,health.context,health.attempt,std::uint8_t(unsigned(audio.playbackWanted)
            | (unsigned(audio.captureWanted)<<1) | (unsigned(audio.captureActive)<<2) | (unsigned(audio.hostReady)<<3)));
#endif
        if(closing && remote.phase==DesktopWorkerPhase::Quarantined) {reportDesktopFailure(true);return true;}
        if(shownContext!=home.context()){shownContext=home.context();paint=true;}
        // Observe exactly one ADV FIFO event, preserving buffered taps; poll
        // input timers even when there is no edge. One owner holds Fn/Aa state.
        traceBoundary(UiTraceStep::InputBegin);
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
        const auto visualBefore=traceContext();
#endif
        const auto raw=cardputerKey(uiAutomationPoll(pollBoard(),now));
#if CONFIG_CSOS_INPUT_TELEMETRY
        const auto pressedBefore=input.physicalPressed();
#endif
        if(token.attempt && !localState.inSession() && (raw.edge==KeyEdge::Reset ||
           (raw.edge==KeyEdge::Down && (raw.key==Key::Option || raw.key==Key::Grave))))closeDesktop();
        const auto visibleInputBefore=hudInputIdentity(input.snapshot());
        input.update(raw,now);
        if(visibleInputBefore!=hudInputIdentity(input.snapshot()))paint=true;
#if CONFIG_CSOS_INPUT_TELEMETRY
        const auto pressedAfter=input.physicalPressed();
        if(pressedBefore!=pressedAfter)inputTelemetryKeyboard(now,pressedAfter,input.snapshot().mode);
#endif
#if CONFIG_CSOS_UI_TRACE && !CONFIG_CSOS_FPS_PROBE
        if(visualBefore!=traceContext())traceBoundary(UiTraceStep::InputChanged);
#endif
        traceBoundary(UiTraceStep::InputEnd);traceBoundary(UiTraceStep::TouchBegin);
        desktopTouch(now);
        if(!localPanelTouch(now))return false;
        if(calibration.active() && !calibration.view().offer && now-calibrationReadAt>=20) {
            const auto current=calibration.view();const auto* shown=presenter.presentedCalibration();
            if(shown && !shown->offer && shown->pen.target && shown->pen.target==current.pen.target) {
                RawTouch point;const auto read=externalDisplay().readTouch(point);
                if(read!=DisplayResult::Busy)calibrationReadAt=now;
                if(read==DisplayResult::Ok)paint=calibration.sample(point,shown->pen.target) || paint;
                else if(read!=DisplayResult::Busy && read!=DisplayResult::Invalid) {
                    showLocalStatus("CS OS: touch failed","Touch read failed.");return false;
                }
            }
        }
        traceBoundary(UiTraceStep::TouchEnd);
        // The input fault belongs to the acquired attempt. A later connection
        // resets it at sessionStarted, after authentication/display handoff.
        if(localState.inSession() && input.failed())failDesktop(Fault::Input);
        updateLocalDiagnostics(now);
        return presentLocal(now);
    }
    NOINLINE_ATTR void updateLocalDiagnostics(std::uint32_t now) {
        if(localState.documentOpen()) {
            DiagnosticFacts facts;facts.home=homeView(home,now,network.networkName(),HomeFocus::Primary);
            facts.frameReady=frameId!=0;facts.videoSample=videoSample;facts.fps=fps;facts.receivedKiBs=receiveKiBs;
            facts.rssi=observation.rssi;facts.channel=observation.channel;facts.address=observation.address;
            AffineCalibration map;facts.calibrationValid=calibration.map(map);
            if(localState.liveDiagnostics()){facts.device=deviceResources(true);facts.batteryPercent=boardBatteryLevel();}
            localState.updateDiagnostics(facts,diagnostics.snapshot());
        }
    }
    // Keep view composition off the input/Connect call chain. Both phases run
    // on the app task, but their large temporary views must not share a frame.
    NOINLINE_ATTR bool presentLocal(std::uint32_t now) {
        traceBoundary(UiTraceStep::HudBegin);
        if(paint || now-lastPaint>=(token.attempt?100u:200u)) {
            if(ownsTft && localState.inSession()) {
                const auto frame=localFrame(now);
                const auto selection=localHudSelection(frame);
                if(selection!=hudSelection){hudSelection=selection;selectedAt=now;}
                std::visit([&](const auto& view) {
                    if constexpr(!std::is_same_v<std::decay_t<decltype(view)>,std::monostate> && !std::is_same_v<std::decay_t<decltype(view)>,HomeView>)hud.queue(view,now-selectedAt);
                },frame);
                if(std::holds_alternative<std::monostate>(frame))hud.queue({input.snapshot(),std::uint16_t(ratio?(10000u+ratio/2)/ratio:0),externalDark});
            } else if(!ownsTft) {
                const auto panel=panelFrame(now);
                if(const auto* homePage=std::get_if<HomeView>(&panel))hud.queue(*homePage);
                else hud.queue(homeView(home,now,network.networkName(),HomeFocus::Primary));
                if(calibration.active())presenter.queue(calibration.view());
                else std::visit([&](const auto& view) {
                    if constexpr(!std::is_same_v<std::decay_t<decltype(view)>,std::monostate>)presenter.queue(view);
                },panel);
            }
            paint=false;lastPaint=now;
        }
        const auto result=ownsTft?hud.tick():presenter.tick(now);
        if(!ownsTft && hud.tick()==DisplayResult::Fault)return false;
        traceBoundary(UiTraceStep::HudEnd);
        const auto* read=ownsTft?hud.presentedDiagnostic():presenter.presentedDiagnostic();
        if(localState.documentOpen() && read && read->kind==DiagnosticDocumentKind::Events)diagnostics.markRead(read->logRevision);
        if(result==DisplayResult::Fault || boardFault()!=BoardFault::None) {
            if(token.attempt)failDesktop(Fault::Display);else return false;
        }
        if(inputTelemetrySessionDue(now))inputTelemetrySession(now,fps,input.snapshot().mode);
#if CONFIG_CSOS_INPUT_TELEMETRY
        if(inputTelemetryStatusDue(now))inputTelemetryStatus(now,deviceResources(),boardBatteryLevel(),home.online()?observation.rssi:-128,input.snapshot().mode);
#endif
        if(now-statusAt>=200) {
            traceBoundary(UiTraceStep::StatusBegin);
            HudStatusView status;status.input=input.snapshot();status.editor=localState.local();status.online=home.online();
            status.ready=frameId!=0;status.batteryPercent=boardBatteryLevel();status.fps=fps;
            status.cpuPercent=deviceResources(false).cpuPercent;
            status.rssi=observation.rssi;
            status.microphoneActive=audio.captureActive;
            bool statusOk=true;
            for(unsigned top=113;top<135 && (!statusValid || hudStatusIdentity(status)!=hudStatusIdentity(previousStatus));top+=6) {
                const auto rows=std::min(6u,135-top);
                bool changed=true;
                const bool rendered=statusValid?rasterizer.renderHudStatusDifference(previousStatus,status,top,rows,hudPixels,240*6,changed):
                    rasterizer.renderHudStatus(status,top,rows,hudPixels,240*6);
                if(!rendered || (changed && !presentBoardHudStatusStrip(top,rows,hudPixels,240*rows))) {
                    statusOk=false;statusValid=false;if(token.attempt)failDesktop(Fault::Display);else return false;break;
                }
            }
            if(statusOk) {previousStatus=status;statusValid=true;}
            statusAt=now;
            traceBoundary(UiTraceStep::StatusEnd);
        }
#if CONFIG_CSOS_UI_AUTOMATION
        if(uiAutomationPending())uiAutomationObserve(automationSnapshot());
#endif
        return true;
    }
};
}
void runApplication() {
    using namespace csos;
    vTaskPrioritySet(nullptr,2); // Local input/state preempts the core1 presentation task (priority1).
    if(externalDisplay().initialize()!=DisplayResult::Ok || !initializeWifiStation()) {
        showBoardStatus("CS OS: initialization failed","Display/network owner unavailable."); return;
    }
    static Application app;
    const auto wifi=wifiSettingsStorage().load(app.profiles);app.recordStorage(wifi);
    app.wifi.observeArchive(wifi);
    const auto access=loadInitialAccessSettings(app.access);app.recordStorage(access);
    const auto device=deviceSettingsStorage().load(app.settings);app.recordStorage(device);
    const auto calibration=app.calibration.load();app.recordStorage(calibration);
    if(device!=BlobResult::Ok && device!=BlobResult::Missing)app.deviceSave=device;
    if(!app.applyBrightness()) {
        showBoardStatus("CS OS: initialization failed","Display light control failed.");return;
    }
    ESP_LOGI("csos_app","fresh_settings wifi=%u access=%u device=%u calibration=%u",static_cast<unsigned>(wifi),static_cast<unsigned>(access),static_cast<unsigned>(device),static_cast<unsigned>(calibration));
    if(!initializeControlWorker(nativeDesktopProbe)) {
        app.diagnostics.fault(DiagnosticArea::Boot,DiagnosticFault::BootWorker,0,0);
        ESP_LOGE("csos_app","Control worker initialization failed");
    }
    if(!initializeDesktopSessionWorker()) {
        app.diagnostics.fault(DiagnosticArea::Boot,DiagnosticFault::BootDesktopWorker,0,0);
        ESP_LOGE("csos_app","Desktop worker initialization failed");
    }
    showBoardStatus("CS OS: Home","Use the external TFT.");
    while(app.tick(static_cast<std::uint32_t>(esp_timer_get_time()/1000))) vTaskDelay(pdMS_TO_TICKS(3));
}
