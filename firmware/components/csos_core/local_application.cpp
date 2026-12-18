#include "csos/text_copy.hpp"
#include "csos/local_application.hpp"
#include <cstring>
#include <algorithm>
#include <type_traits>
namespace csos {
namespace {
bool same(SessionToken a,SessionToken b) { return a.context==b.context && a.attempt==b.attempt; }
}
LocalApplication::LocalApplication(HomeState& h,NetworkRuntime& n,WifiSetup& w,AccessSetup& a,SessionNetworkSetup& p,const char* host,GuideMeasure measure,bool developerMicrophoneTrace,bool developerBleTrial)
    :home_(h),network_(n),wifi_(w),access_(a),pending_(p),host_(host),navigation_(developerMicrophoneTrace,developerBleTrial),guide_(measure),document_(measure),accessGeneration_(a.changeGeneration()) {}
MenuContext LocalApplication::context(std::uint32_t now) const {
    return {home_.context(),inSession_,controlState_?controlStart_ && !controlBusy_:home_.canStart(now),
        controlState_?controlStop_:home_.canStop(now),playback_,capture_,captureActive_,traceWanted_,bleTrial_};
}
LocalFrame LocalApplication::frame(std::uint32_t now) const {
    switch(focus_) {
    case Focus::Document:return document_.view();
    case Focus::Guide:return guide_.view();
    case Focus::Menu: {
        auto view=menuView(navigation_,context(now));
        if(busy_) std::strcpy(view.notice,"Wait for the Codespace status check");
        return view;
    }
    case Focus::Access: return access_.view(inSession_);
    case Focus::Wifi: {
        auto view=wifiSetupView(wifi_,inSession_);
        if(candidateRequest_) {
            view.candidateRequest=candidateRequest_; view.confirmCandidate=true;
            view.title=WifiText::ConfirmChange; view.help=WifiText::ChangeHelp;
        }
        return view;
    }
    case Focus::Base: break;
    }
    if(inSession_) return {};
    auto view=homeView(home_,now,network_.networkName(),homeInput_.focus());
    const auto& change=network_.change();
    const char* notice="";
    if(change.phase()!=NetworkChangePhase::Idle)notice="Connecting to Wi-Fi...";
    else if(change.outcome()==NetworkChangeOutcome::Failed)
        notice=home_.online()?"Change failed; previous Wi-Fi kept":"Wi-Fi connection failed; check network";
    else if(change.outcome()==NetworkChangeOutcome::Cancelled)notice="Wi-Fi change cancelled";
    else if(change.outcome()==NetworkChangeOutcome::Connected)
        notice=change.saveState()==NetworkSaveState::Saved?"Wi-Fi connected and saved":
            change.saveState()==NetworkSaveState::Failed?"Connected; Wi-Fi profile not saved":"Wi-Fi connected";
    copyText(view.notice,notice);
    if(controlState_ && (controlBusy_ || (view.primary==HomeAction::StartCodespace && !controlStart_))) view.primaryEnabled=false;
    if(changingNetwork()) {
        const auto& change=network_.change();
        const bool disconnecting=change.phase()==NetworkChangePhase::DisconnectingOnly;
        const bool restoring=change.cancelling() || change.phase()==NetworkChangePhase::DisconnectingToRestore
            || change.phase()==NetworkChangePhase::Restoring;
        view.phase=disconnecting?HomePhase::DisconnectingNetwork:restoring?HomePhase::RestoringNetwork:HomePhase::ChangingNetwork;
        view.primary=HomeAction::CancelNetworkChange; view.primaryEnabled=!restoring && !disconnecting;
        view.manageEnabled=false; view.focus=HomeFocus::Primary; view.networkAttempt=change.attempt();
    }
    return view;
}
bool LocalApplication::changingNetwork() const {
    return !inSession_ && network_.phase()==NetworkRuntimePhase::Changing;
}
bool LocalApplication::cancelNetworkChange(std::uint32_t attempt,std::uint32_t context) {
    const auto& change=network_.change();
    if(!changingNetwork() || context!=home_.context() || attempt!=change.attempt() || change.cancelling()
        || (change.phase()!=NetworkChangePhase::Disconnecting && change.phase()!=NetworkChangePhase::Testing)) return false;
    network_.cancelChange(); return true;
}
bool LocalApplication::local() const { return focus_!=Focus::Base || !inSession_; }
void LocalApplication::gesture(ControlGesture::Action action) {
    if(changingNetwork()) return;
    if(action==ControlGesture::Close && (focus_==Focus::Menu || focus_==Focus::Guide || focus_==Focus::Document)) {
        guide_.close();document_.close();
        navigation_.close(); focus_=Focus::Base; busy_=false;
    } else if(focus_==Focus::Base && (action==ControlGesture::Open || (action==ControlGesture::Cycle && !inSession_))) {
        navigation_.open(inSession_); focus_=Focus::Menu; busy_=false;
    }
}
bool LocalApplication::sessionAcquired(SessionToken token) {
    if(inSession_ || changingNetwork() || focus_!=Focus::Base || !token.context || !token.attempt) return false;
    session_=token; inSession_=true; return true;
}
bool LocalApplication::sessionReleased(SessionToken token) {
    if(!inSession_ || !same(token,session_)) return false;
    // Only the real session owner calls this after socket/media/input cleanup.
    // Failed/Idle alone is not proof that those resources have been released.
    pending_.sessionReleased(token); wifi_.close(); candidateRequest_=0;
    LocalKey reset{}; reset.event.edge=KeyEdge::Reset; access_.accept(reset,{});
    guide_.close();document_.close();navigation_.close(); focus_=Focus::Base; inSession_=false; session_={}; busy_=false;
    return true;
}
bool LocalApplication::openNetwork() {
    if(changingNetwork() || controlBusy_ || !wifi_.open(network_.activeProfile())) return false;
    copyText(pickerActiveName_,network_.networkName()); forgetObserved_=false;
    resumeNetwork_=resumeNetwork_ || !network_.automaticPaused();
    network_.pause(true); candidateRequest_=0; navigation_.close(); focus_=Focus::Wifi; busy_=false;
    return true;
}
LocalRequest LocalApplication::command(const LocalCommand& command) {
    if(command.action==LocalAction::None) return {};
    if(command.action==LocalAction::Diagnostics || command.action==LocalAction::Measures ||
       command.action==LocalAction::Events || command.action==LocalAction::DeviceInfo) {
        const auto kind=command.action==LocalAction::Diagnostics?DiagnosticDocumentKind::Diagnostics:
            command.action==LocalAction::Measures?DiagnosticDocumentKind::Measures:
            command.action==LocalAction::Events?DiagnosticDocumentKind::Events:DiagnosticDocumentKind::DeviceInfo;
        if(document_.open(kind,inSession_))focus_=Focus::Document;
        return {};
    }
    if(command.action==LocalAction::Guide) {
        if(guide_.open(inSession_))focus_=Focus::Guide;
        return {};
    }
    if(command.action==LocalAction::Network) { openNetwork(); return {}; }
    if(command.action==LocalAction::GithubAccess || command.action==LocalAction::ServiceAccess || command.action==LocalAction::DesktopAccess) {
        if(controlBusy_) { busy_=true; return {}; }
        const auto group=command.action==LocalAction::GithubAccess?AccessGroup::Github:
            command.action==LocalAction::ServiceAccess?AccessGroup::Service:AccessGroup::Desktop;
        if(!access_.open(group,host_,home_.lifecyclePending())) {
            busy_=group==AccessGroup::Github && home_.lifecyclePending(); return {};
        }
        navigation_.close(); focus_=Focus::Access; busy_=false; return {};
    }
    if(navigation_.page()==MenuPage::Closed) focus_=Focus::Base;
    return command;
}
LocalRequest LocalApplication::homeIntent(const HomeIntent& intent) {
    if(!intent.requested)return {};
    if(controlState_ && (intent.action==HomeAction::StartCodespace || intent.action==HomeAction::ConnectDesktop) &&
       (controlBusy_ || (intent.action==HomeAction::StartCodespace && !controlStart_)))return {};
    if(intent.action==HomeAction::Manage)gesture(ControlGesture::Open);
    else if(intent.action==HomeAction::ChooseNetwork)openNetwork();
    else return intent;
    return {};
}
LocalDispatch LocalApplication::tap(int x,int y,const LocalFrame& displayed,std::uint32_t now) {
    if(inSession_ || x<0 || x>=320 || y<0 || y>=240)return {};
    const auto current=frame(now);LocalDispatch result;
    if(focus_==Focus::Document) {
        const auto* shown=std::get_if<DiagnosticDocumentView>(&displayed);const auto* active=std::get_if<DiagnosticDocumentView>(&current);
        if(!shown || !active || !document_.controlsCurrent(*shown))return {};
        const auto key=diagnosticControlHit(*shown,x,y);
        if(key==Key::None)return {};
        LocalKey event;event.event={0,key,KeyEdge::Down};return accept(event,displayed,now);
    }
    if(focus_==Focus::Guide) {
        const auto* shown=std::get_if<GuideView>(&displayed);const auto* active=std::get_if<GuideView>(&current);
        if(!shown || !active || shown->revision!=active->revision)return {};
        const auto key=guideControlHit(*shown,x,y);
        if(key==Key::None)return {};
        LocalKey event;event.event={0,key,KeyEdge::Down};return accept(event,displayed,now);
    }
    if(focus_==Focus::Menu) {
        const auto* shown=std::get_if<MenuView>(&displayed);const auto* active=std::get_if<MenuView>(&current);
        if(!shown || !active || shown->position!=active->position || shown->identity.page!=active->identity.page ||
           shown->identity.navigation!=active->identity.navigation || shown->identity.context.generation!=active->identity.context.generation ||
           shown->identity.context.canStart!=active->identity.context.canStart || shown->identity.context.canStop!=active->identity.context.canStop)return {};
        const auto key=menuControlHit(*shown,x,y);
        if(key!=Key::None) {LocalKey event;event.event={0,key,KeyEdge::Down};return accept(event,displayed,now);}
    }
    if(focus_==Focus::Base) {
        const auto* shown=std::get_if<HomeView>(&displayed);const auto* active=std::get_if<HomeView>(&current);
        HomeFocus hit;
        if(!shown || !active || !homeHit(x,y,hit) || shown->context!=active->context || shown->primary!=active->primary ||
           shown->primaryEnabled!=active->primaryEnabled || shown->manageEnabled!=active->manageEnabled)return {};
        if(changingNetwork()) {
            if(hit==HomeFocus::Primary)result.consumed=cancelNetworkChange(shown->networkAttempt,shown->context);
        }else {result.consumed=true;result.request=homeIntent(homeInput_.tap(x,y,*shown,home_,now));}
    }else if(y>=LocalListTop && y<LocalListTop+4*LocalListPitch) {
        const auto row=unsigned((y-LocalListTop)/LocalListPitch);
        const auto choose=[&](unsigned position,unsigned total){return std::min(position?position-1:0,total>4?total-4:0)+row;};
        if(focus_==Focus::Menu) {
            const auto* shown=std::get_if<MenuView>(&displayed);const auto* active=std::get_if<MenuView>(&current);
            if(!shown || !active || row>=shown->rowCount || shown->position!=active->position || shown->total!=active->total ||
               shown->rows[row].enabled!=active->rows[row].enabled ||
               shown->identity.page!=active->identity.page || shown->identity.navigation!=active->identity.navigation ||
               shown->identity.context.generation!=active->identity.context.generation)return {};
            result.consumed=true;busy_=false;
            result.request=command(navigation_.choose(choose(shown->position,shown->total),shown->identity,context(now)));
        }else if(focus_==Focus::Wifi) {
            const auto* shown=std::get_if<WifiSetupView>(&displayed);const auto* active=std::get_if<WifiSetupView>(&current);
            if(!shown || !active || row>=shown->rowCount || shown->position!=active->position || shown->total!=active->total ||
               shown->request!=active->request || shown->page!=active->page)return {};
            result.consumed=wifi_.choose(choose(shown->position,shown->total),shown->page,shown->request);
        }
    }
    if(result.consumed)tick(now);
    return result;
}
LocalDispatch LocalApplication::accept(const LocalKey& key,const LocalFrame& displayed,std::uint32_t now) {
    LocalDispatch result; result.consumed=local();
    if(!result.consumed) return result;
    if(changingNetwork()) {
        // Reference servicePreDesktop's manual-change branch accepts Opt/Esc
        // (or a calibrated primary tap), ignores ordinary navigation/Enter.
        if(key.event.edge==KeyEdge::Down && (key.event.key==Key::Option || key.event.key==Key::Grave))
            cancelNetworkChange(network_.change().attempt(),home_.context());
        return result;
    }
    switch(focus_) {
    case Focus::Document: {
        if(key.event.edge==KeyEdge::Reset){document_.close();navigation_.close();focus_=Focus::Base;break;}
        if(key.event.edge==KeyEdge::Down && key.event.key==Key::Grave){document_.close();focus_=Focus::Menu;break;}
        const auto* shown=std::get_if<DiagnosticDocumentView>(&displayed);const auto& current=document_.view();
        if(shown && document_.controlsCurrent(*shown)) {
            if(key.event.edge==KeyEdge::Down && key.event.key==Key::Enter && !key.control && !key.alt && current.kind==DiagnosticDocumentKind::Diagnostics)
                result.request=LocalCommand{LocalAction::CheckStatus,home_.context()};
            else document_.accept(key,*shown);
        }
        break;
    }
    case Focus::Guide: {
        if(key.event.edge==KeyEdge::Reset){guide_.close();navigation_.close();focus_=Focus::Base;break;}
        if(key.event.edge==KeyEdge::Down && key.event.key==Key::Grave){guide_.close();focus_=Focus::Menu;break;}
        const auto* shown=std::get_if<GuideView>(&displayed);
        if(shown)guide_.accept(key,*shown);
        break;
    }
    case Focus::Base: {
        // Opt is resolved by the physical input owner's tap/hold timer.
        if(key.event.key==Key::Option) break;
        const auto* shown=std::get_if<HomeView>(&displayed); const HomeView blank{};
        result.request=homeIntent(homeInput_.accept(key,shown?*shown:blank,home_,now));
        break;
    }
    case Focus::Menu: {
        const auto* shown=std::get_if<MenuView>(&displayed); const MenuSnapshot blank{};
        if(key.event.edge==KeyEdge::Down) busy_=false;
        result.request=command(navigation_.accept(key,shown?shown->identity:blank,context(now)));
        if(navigation_.page()==MenuPage::Closed && focus_==Focus::Menu) focus_=Focus::Base;
        break;
    }
    case Focus::Access: {
        const auto* shown=std::get_if<AccessView>(&displayed);
        access_.accept(key,shown?shown->identity:AccessIdentity{}); break;
    }
    case Focus::Wifi: {
        const bool cancel=key.event.edge==KeyEdge::Reset || (key.event.edge==KeyEdge::Down &&
            (key.event.key==Key::Option || key.event.key==Key::Grave));
        if(candidateRequest_) {
            if(cancel) { pending_.cancelEdit(candidateRequest_); candidateRequest_=0; wifi_.close(); }
            else if(key.event.edge==KeyEdge::Down && key.event.key==Key::Enter) {
                const auto* shown=std::get_if<WifiSetupView>(&displayed);
                if(shown && shown->inSession && shown->confirmCandidate && shown->candidateRequest==candidateRequest_
                    && pending_.confirm(candidateRequest_,session_)) { candidateRequest_=0; wifi_.close(); }
            }
        } else {
            if(wifi_.page()==WifiSetupPage::ConfirmRecovery && key.event.edge==KeyEdge::Down && key.event.key==Key::Enter) {
                const auto* shown=std::get_if<WifiSetupView>(&displayed);
                if(!shown || shown->page!=WifiSetupPage::ConfirmRecovery || shown->request!=wifi_.scanRequest() || shown->inSession!=inSession_)break;
            }
            if(wifi_.page()==WifiSetupPage::ConfirmForget && key.event.edge==KeyEdge::Down && key.event.key==Key::Enter) {
                const auto* shown=std::get_if<WifiSetupView>(&displayed);
                if(!shown || shown->page!=WifiSetupPage::ConfirmForget || shown->request!=wifi_.scanRequest()
                    || !shown->forgetRequest || shown->forgetRequest!=wifi_.forgetRequest() || shown->inSession!=inSession_) break;
            }
            wifi_.accept(key);
        }
        break;
    }
    }
    tick(now); return result;
}
void LocalApplication::tick(std::uint32_t now) {
    const auto& change=network_.change();
    if(change.attempt()!=networkSaveAttempt_ && (change.saveState()==NetworkSaveState::Saved || change.saveState()==NetworkSaveState::Failed)) {
        networkSaveAttempt_=change.attempt();wifi_.observeArchive(change.saveResult());
    }
    if(access_.changeGeneration()!=accessGeneration_) {
        accessGeneration_=access_.changeGeneration(); home_.invalidate();
    }
    // Result pages already advertise Any key: back. Keep every access outcome
    // readable until that displayed-page action or the existing cancel route.
    if(focus_==Focus::Access && access_.page()==AccessPage::Closed)focus_=Focus::Base;
    if(focus_==Focus::Wifi) {
        if(wifi_.forgottenActive() && !forgetObserved_) {
            forgetObserved_=true; forgetPending_=pickerActiveName_[0]!=0;
            std::memcpy(forgottenName_,pickerActiveName_,sizeof forgottenName_);
        }
        if(wifi_.page()==WifiSetupPage::CandidateReady && !candidateRequest_) {
            candidateRequest_=pending_.prepare(wifi_.candidate(),inSession_,session_,wifi_.savePolicy());
            if(candidateRequest_ && !inSession_) { candidateRequest_=0; wifi_.close(); }
        }
        if(wifi_.page()==WifiSetupPage::Closed) focus_=Focus::Base;
    }
    // A checked deletion can race with cancellation of automatic recovery.
    // Keep notifying after the page closes until that same owner accepts it.
    if(forgetPending_ && network_.forgottenActive(forgottenName_,inSession_,now)) {
        forgetPending_=false; forgottenName_[0]=0;
    }
    pending_.tick(now);
    if(resumeNetwork_ && focus_!=Focus::Wifi && !pending_.confirmationPending() && !pending_.pendingName()[0]
        && network_.change().phase()==NetworkChangePhase::Idle) {
        network_.pause(false); resumeNetwork_=false;
    }
}
std::uint64_t localTouchOwner(const LocalFrame& frame, std::uint32_t context, SessionToken token) {
    // These tags identify touch ownership, not HUD selection or paint sequence.
    return std::visit([&](const auto& view) -> std::uint64_t {
        using View = std::decay_t<decltype(view)>;
        if constexpr (std::is_same_v<View, HomeView>) {
            if (view.context != context) return 0;
            return (std::uint64_t{1} << 56) | (std::uint64_t(view.primary) << 48)
                | (std::uint64_t(view.primaryEnabled) << 40)
                | (std::uint64_t(view.manageEnabled) << 41)
                | (view.primary == HomeAction::CancelDesktop ? token.attempt : view.networkAttempt);
        } else if constexpr (std::is_same_v<View, MenuView>) {
            if (view.position >= 256 || view.identity.context.generation != context) return 0;
            return (std::uint64_t{2} << 56) | (std::uint64_t(view.identity.page) << 48)
                | (std::uint64_t(view.identity.navigation) << 16)
                | (std::uint64_t(view.identity.context.canStart) << 8)
                | (std::uint64_t(view.identity.context.canStop) << 9) | view.position;
        } else if constexpr (std::is_same_v<View, WifiSetupView>) {
            if (view.page != WifiSetupPage::Networks && view.page != WifiSetupPage::Forget) return 0;
            return (std::uint64_t{3} << 56) | (std::uint64_t(view.page) << 48)
                | (std::uint64_t(view.request) << 16) | view.position;
        } else if constexpr (std::is_same_v<View, GuideView>) {
            if (view.inSession || !view.revision) return 0;
            return (std::uint64_t{4} << 56) | (std::uint64_t(view.revision) << 16)
                | (std::uint64_t(view.topic) << 8) | view.part;
        } else if constexpr (std::is_same_v<View, DiagnosticDocumentView>) {
            if (view.inSession || !view.revision) return 0;
            return (std::uint64_t{5} << 56) | (std::uint64_t(view.revision) << 16) | view.page;
        } else {
            return 0;
        }
    }, frame);
}
} // namespace csos
