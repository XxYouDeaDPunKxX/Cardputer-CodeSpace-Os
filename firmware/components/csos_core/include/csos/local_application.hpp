#pragma once
#include "csos/access_setup.hpp"
#include "csos/device_recovery.hpp"
#include "csos/guide.hpp"
#include "csos/diagnostic_document.hpp"
#include "csos/control_gesture.hpp"
#include "csos/local_navigation_view.hpp"
#include "csos/session_network_setup.hpp"
#include "csos/wifi_setup_view.hpp"
#include <variant>
#include <type_traits>

namespace csos {
using LocalFrame=std::variant<std::monostate,HomeView,MenuView,WifiSetupView,AccessView,GuideView,DeviceRecoveryView,DiagnosticDocumentView>;
using LocalRequest=std::variant<std::monostate,HomeIntent,LocalCommand>;
// Separate identities: touch ownership includes context, HUD selection does not.
std::uint64_t localTouchOwner(const LocalFrame&,std::uint32_t context,SessionToken);
// Visible composition preserves the App task's bounded variant storage.
inline std::array<std::uint32_t,4> localHudSelection(const LocalFrame& frame) {
    return std::visit([](const auto& view)->std::array<std::uint32_t,4> {
        using View=std::decay_t<decltype(view)>;
        if constexpr(std::is_same_v<View,MenuView>)return {1,view.identity.navigation,static_cast<std::uint32_t>(view.identity.page),view.position};
        else if constexpr(std::is_same_v<View,WifiSetupView>)return {2,view.request,static_cast<std::uint32_t>(view.page),view.position};
        else if constexpr(std::is_same_v<View,AccessView>)return {3,view.identity.revision,static_cast<std::uint32_t>(view.identity.page),static_cast<std::uint32_t>(view.identity.field)};
        else if constexpr(std::is_same_v<View,GuideView>)return {4,view.revision,view.topic,view.part};
        else if constexpr(std::is_same_v<View,DeviceRecoveryView>)return {5,view.revision,0,0};
        else if constexpr(std::is_same_v<View,DiagnosticDocumentView>)return {6,view.revision,static_cast<std::uint32_t>(view.kind),view.page};
        else return {};
    },frame);
}
struct LocalDispatch { bool consumed=false; LocalRequest request{}; };
// Application-task local focus owner. The physical input/session owner handles
// remote key policy and Opt cancellation/release ordering before calling here.
class LocalApplication {
public:
    LocalApplication(HomeState&,NetworkRuntime&,WifiSetup&,AccessSetup&,SessionNetworkSetup&,const char* configuredHost,GuideMeasure=nullptr,bool developerMicrophoneTrace=false,bool developerBleTrial=false);
    LocalFrame frame(std::uint32_t now) const;
    LocalDispatch accept(const LocalKey&,const LocalFrame& displayed,std::uint32_t now);
    LocalDispatch tap(int x,int y,const LocalFrame& displayed,std::uint32_t now);
    void gesture(ControlGesture::Action);
    void tick(std::uint32_t now);
    bool sessionAcquired(SessionToken);
    bool sessionReleased(SessionToken);
    // Calibrated Home tap uses the displayed attempt/context; keyboard cancel
    // uses the current one. A late tap cannot cancel another transaction.
    bool cancelNetworkChange(std::uint32_t attempt,std::uint32_t context);
    bool local() const;
    bool inSession() const { return inSession_; }
    bool configurationOpen() const { return focus_==Focus::Wifi || focus_==Focus::Access; }
    void updateDiagnostics(const DiagnosticFacts& facts,const DiagnosticSnapshot& log) {document_.update(facts,log);}
    bool documentOpen() const {return focus_==Focus::Document;}
    bool liveDiagnostics() const {
        return focus_==Focus::Document && (document_.view().kind==DiagnosticDocumentKind::Diagnostics ||
            document_.view().kind==DiagnosticDocumentKind::Measures);
    }
    void setControlState(bool busy,bool canStart,bool canStop) {
        controlState_=true; controlBusy_=busy; controlStart_=canStart; controlStop_=canStop;
    }
    void setMediaWanted(bool playback,bool capture) { playback_=playback; capture_=capture; }
    void setMicrophoneTraceState(bool active,bool wanted) {captureActive_=active;traceWanted_=wanted;}
    void setBleTrialState(BleTrialStatus status) {bleTrial_=status;}
private:
    enum class Focus { Base,Menu,Wifi,Access,Guide,Document };
    MenuContext context(std::uint32_t now) const;
    bool openNetwork();
    bool changingNetwork() const;
    LocalRequest command(const LocalCommand&);
    LocalRequest homeIntent(const HomeIntent&);
    HomeState& home_;
    NetworkRuntime& network_;
    WifiSetup& wifi_;
    AccessSetup& access_;
    SessionNetworkSetup& pending_;
    const char* host_;
    LocalNavigation navigation_;
    Guide guide_;
    DiagnosticDocument document_;
    HomeInput homeInput_;
    Focus focus_=Focus::Base;
    SessionToken session_{};
    std::uint32_t accessGeneration_=0,candidateRequest_=0;
    std::uint32_t networkSaveAttempt_=0;
    char pickerActiveName_[33]{},forgottenName_[33]{};
    bool inSession_=false,playback_=false,capture_=false,busy_=false,resumeNetwork_=false;
    bool forgetPending_=false,forgetObserved_=false;
    bool controlState_=false,controlBusy_=false,controlStart_=false,controlStop_=false;
    bool captureActive_=false,traceWanted_=false;
    BleTrialStatus bleTrial_{};
};
} // namespace csos
