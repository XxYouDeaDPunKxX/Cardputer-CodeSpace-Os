#include "csos/local_presenter.hpp"
#include <type_traits>
#include <algorithm>
#include <cstring>
#include <tuple>
namespace csos {
namespace {
// Exact content keys, as in the reference AppViewCache. Compare fields, never
// struct padding or hashes. New input identities may be published without a
// pixel transfer when the page itself is unchanged.
template<std::size_t N> bool textEqual(const char (&a)[N],const char (&b)[N]) {return std::memcmp(a,b,N)==0;}
template<std::size_t N,std::size_t M> bool textEqual(const char (&a)[N][M],const char (&b)[N][M]) {return std::memcmp(a,b,N*M)==0;}
bool sameView(const HomeView& a,const HomeView& b) {
    return std::tie(a.phase,a.primary,a.focus,a.context,a.networkAttempt,a.host,a.desktop,a.primaryEnabled,a.online,a.pending,a.hostFresh,a.desktopFresh,a.manageEnabled)==
           std::tie(b.phase,b.primary,b.focus,b.context,b.networkAttempt,b.host,b.desktop,b.primaryEnabled,b.online,b.pending,b.hostFresh,b.desktopFresh,b.manageEnabled)
        && textEqual(a.network,b.network) && textEqual(a.notice,b.notice);
}
bool sameView(const MenuView& a,const MenuView& b) {
    const auto context=[](const MenuView& v) {const auto& c=v.identity.context;
        return std::tie(v.identity.page,v.identity.navigation,c.generation,c.inSession,c.canStart,c.canStop,c.playbackWanted,c.captureWanted,c.captureActive,c.traceWanted,
                        v.confirmation,v.rowCount,v.position,v.total,v.saveFailed,v.lightFailed,v.lightTarget,v.brightnessPercent);};
    if(context(a)!=context(b) || !textEqual(a.title,b.title) || !textEqual(a.notice,b.notice) || !textEqual(a.help,b.help))return false;
    for(unsigned n=0;n<4;++n) {const auto& x=a.rows[n];const auto& y=b.rows[n];
        if(std::tie(x.selected,x.enabled,x.action)!=std::tie(y.selected,y.enabled,y.action) || !textEqual(x.label,y.label) || !textEqual(x.detail,y.detail))return false;}
    return true;
}
bool sameView(const WifiSetupView& a,const WifiSetupView& b) {
    const auto fields=[](const WifiSetupView& v) {return std::tie(v.request,v.candidateRequest,v.forgetRequest,v.confirmCandidate,v.inSession,v.page,v.title,v.notice,v.help,v.rowCount,v.position,v.total,v.secret,v.revealed,v.truncated);};
    if(fields(a)!=fields(b) || !textEqual(a.label,b.label) || !textEqual(a.value,b.value))return false;
    for(unsigned n=0;n<4;++n) {const auto& x=a.rows[n];const auto& y=b.rows[n];
        if(x.selected!=y.selected || !textEqual(x.label,y.label) || !textEqual(x.detail,y.detail))return false;}
    return true;
}
bool sameView(const AccessView& a,const AccessView& b) {
    const auto fields=[](const AccessView& v) {return std::tie(v.identity.revision,v.identity.page,v.identity.field,v.secret,v.revealed,v.inSession,v.recovery,v.outcome);};
    return fields(a)==fields(b) && textEqual(a.title,b.title) && textEqual(a.label,b.label) && textEqual(a.value,b.value) && textEqual(a.recoveryLines,b.recoveryLines);
}
bool sameView(const CalibrationView& a,const CalibrationView& b) {
    const auto fields=[](const CalibrationView& v) {const auto& p=v.pen;return std::tie(v.revision,v.offer,v.skipSelected,v.connectRequested,v.storage,v.replaceDamaged,v.restarted,
        p.stage,p.run,p.target,p.position,p.total,p.crosshair.x,p.crosshair.y,p.acquired,p.retry,p.errors.count,p.errors.rms,p.errors.maximum,p.saveResult);};
    return fields(a)==fields(b);
}
bool sameView(const GuideView& a,const GuideView& b) {
    return std::tie(a.revision,a.topic,a.part,a.parts,a.rows,a.inSession)==std::tie(b.revision,b.topic,b.part,b.parts,b.rows,b.inSession)
        && textEqual(a.title,b.title) && textEqual(a.command,b.command) && textEqual(a.lines,b.lines);
}
bool sameView(const DeviceRecoveryView& a,const DeviceRecoveryView& b) {
    const auto fields=[](const DeviceRecoveryView& v) {return std::tie(v.revision,v.inSession,v.result,v.candidate.hudBrightness,v.candidate.tftBrightness,v.candidate.quality,v.candidate.fpsCap);};
    return fields(a)==fields(b) && textEqual(a.title,b.title) && textEqual(a.lines,b.lines);
}
bool sameView(const DiagnosticDocumentView& a,const DiagnosticDocumentView& b) {
    return std::tie(a.revision,a.controls,a.kind,a.page,a.pages,a.rows,a.inSession,a.logRevision)==std::tie(b.revision,b.controls,b.kind,b.page,b.pages,b.rows,b.inSession,b.logRevision)
        && textEqual(a.title,b.title) && textEqual(a.lines,b.lines);
}
bool sameView(const OperationalHudView& a,const OperationalHudView& b) {
    return hudInputIdentity(a.input)==hudInputIdentity(b.input) && a.zoomPercent==b.zoomPercent && a.blank==b.blank;
}
template<class Frame> bool sameFrame(const Frame& next,const Frame& prior) {
    return std::visit([&](const auto& view) {
        using T=std::decay_t<decltype(view)>;
        if constexpr(std::is_same_v<T,std::monostate>)return false;
        else {const auto* old=std::get_if<T>(&prior);return old && sameView(view,*old);}
    },next);
}
}
std::uint32_t LocalPresenter::queue(const DiagnosticDocumentView& view) {return view.inSession?0:queueView(view);}
const DiagnosticDocumentView* LocalPresenter::presentedDiagnostic() const {return std::get_if<DiagnosticDocumentView>(&presented_.view);}
std::uint32_t HudPresenter::queue(const DiagnosticDocumentView& view,std::uint32_t age) {return view.inSession?queueView(view,age):0;}
std::uint32_t LocalPresenter::queue(const DeviceRecoveryView& view) {return view.inSession?0:queueView(view);}
const DeviceRecoveryView* LocalPresenter::presentedDeviceRecovery() const {return std::get_if<DeviceRecoveryView>(&presented_.view);}
std::uint32_t HudPresenter::queue(const DeviceRecoveryView& view,std::uint32_t age) {return view.inSession?queueView(view,age):0;}
std::uint32_t LocalPresenter::queue(const GuideView& view) {return view.inSession?0:queueView(view);}
const GuideView* LocalPresenter::presentedGuide() const {return std::get_if<GuideView>(&presented_.view);}
std::uint32_t HudPresenter::queue(const GuideView& view,std::uint32_t age) {return view.inSession?queueView(view,age):0;}
std::uint32_t LocalPresenter::queue(const CalibrationView& view) { return queueView(view); }
const CalibrationView* LocalPresenter::presentedCalibration() const { return std::get_if<CalibrationView>(&presented_.view); }
std::uint32_t HudPresenter::queue(const OperationalHudView& view,std::uint32_t selectedAge) {
    return queueView(view,selectedAge);
}
std::uint32_t LocalPresenter::queue(const AccessView& view) {
    if(view.inSession) return 0;
    return queueView(view);
}
const AccessView* LocalPresenter::presentedAccess() const { return std::get_if<AccessView>(&presented_.view); }
std::uint32_t HudPresenter::queue(const AccessView& view,std::uint32_t selectedAge) {
    if(!view.inSession) return 0;
    return queueView(view,selectedAge);
}
std::uint32_t HudPresenter::queue(const MenuView& view,std::uint32_t selectedAge) {
    if(!view.identity.context.inSession) return 0;
    return queueView(view,selectedAge);
}
std::uint32_t HudPresenter::queue(const WifiSetupView& view,std::uint32_t selectedAge) {
    if(!view.inSession) return 0;
    return queueView(view,selectedAge);
}
DisplayResult HudPresenter::tick() {
    if(failed_) return DisplayResult::Fault;
    if(!write_ || !pixels_ || capacity_<240*6) return DisplayResult::Invalid;
    if(!activeRevision_ && queuedRevision_) {
        active_=queued_; activeAge_=queuedAge_; activeRevision_=queuedRevision_;
        queuedRevision_=0; row_=0;
        // Menu, Wi-Fi and access renderers consume selection age for marquee. Static
        // documents must not rescan19 strips when their pixels cannot change.
        const bool animated=std::holds_alternative<MenuView>(active_) || std::holds_alternative<WifiSetupView>(active_)
            || std::holds_alternative<AccessView>(active_);
        if(resident_ && (!animated || activeAge_==presentedAge_) && sameFrame(active_,presented_)) {
            presented_=active_;presentedRevision_=activeRevision_;activeRevision_=0;
            return DisplayResult::Ok;
        }
    }
    if(!activeRevision_) return DisplayResult::Ok;
    const auto rows=std::min(6u,113-row_);
    bool changed=true;
    const bool rendered=std::visit([&](const auto& view) {
        if constexpr(std::is_same_v<std::decay_t<decltype(view)>,std::monostate>) return false;
        else {
            const auto* prior=std::get_if<std::decay_t<decltype(view)>>(&presented_);
            if(resident_ && prior)return rasterizer_.renderHudDifference(view,*prior,activeAge_,presentedAge_,row_,rows,pixels_,capacity_,changed);
            return rasterizer_.renderHud(view,activeAge_,row_,rows,pixels_,capacity_);
        }
    },active_);
    if(!rendered
        || (changed && !write_(row_,rows,pixels_,240*rows))) { failed_=true; return DisplayResult::Fault; }
    row_+=rows;
    // At most one strip per app turn, including unchanged strips. Comparing
    // an entire display synchronously would starve input and other owners.
    if(row_<113)return DisplayResult::Busy;
    presented_=active_;presentedAge_=activeAge_;resident_=true;
    presentedRevision_=activeRevision_; activeRevision_=0;
    return DisplayResult::Ok;
}
std::uint32_t LocalPresenter::queue(const MenuView& view) {
    if (view.identity.context.inSession) return 0; // Session controls belong to the Cardputer HUD.
    return queueView(view);
}
const MenuView* LocalPresenter::presentedMenu() const { return std::get_if<MenuView>(&presented_.view); }
std::uint32_t LocalPresenter::nextRevision() {
    if (++sequence_ == 0) ++sequence_;
    return sequence_;
}
std::uint32_t LocalPresenter::queue(const HomeView& view) {
    return queueView(view);
}
std::uint32_t LocalPresenter::queue(const WifiSetupView& view) {
    if(view.inSession) return 0;
    return queueView(view);
}
DisplayResult LocalPresenter::suspend() {
    suspended_=true; queued_={};
    const auto result=display_.pollCompletion();
    if(result!=DisplayResult::Ok) return result;
    pending_=false; active_={}; presented_={}; row_=0;
    return DisplayResult::Ok;
}
bool LocalPresenter::resume() {
    if(!suspended_ || failed_ || pending_ || display_.pending() ||
       active_.revision || queued_.revision || presented_.revision) return false;
    suspended_=false; return true;
}
DisplayResult LocalPresenter::tick(std::uint32_t now) {
    if(suspended_) {
        const auto result=suspend();
        return failed_ && result==DisplayResult::Ok ? DisplayResult::Fault : result;
    }
    if (failed_) return DisplayResult::Fault;
    if (!validStorage()) return DisplayResult::Invalid;
    if (pending_) {
        const auto result = display_.pollCompletion();
        if (result == DisplayResult::Busy && now - submittedAt_ < 2000u) return result;
        if (result != DisplayResult::Ok) { failed_ = true; return DisplayResult::Fault; }
        pending_ = false;
        if (row_ == 240) {
            presented_ = active_;
            active_.view = std::monostate{};
        }
    }
    if (active_.view.index() == 0 && queued_.view.index() != 0) {
        // A preceding producer may still retain this strip/display. Its owner
        // keeps its own timeout; never render over unobserved DMA completion.
        const auto ready = display_.pollCompletion();
        if (ready == DisplayResult::Busy) return ready;
        if (ready != DisplayResult::Ok) { failed_ = true; return DisplayResult::Fault; }
        active_ = queued_; queued_.view = std::monostate{};
        row_ = 0;
        if(presented_.revision && sameFrame(active_.view,presented_.view)) {
            presented_=active_;active_.view=std::monostate{};
            return DisplayResult::Ok;
        }
    }
    if (active_.view.index() == 0) return DisplayResult::Ok;
    const auto rows=std::min({LocalRasterizer::MaxTftRows,unsigned(capacity_/(320*2)),240-row_});
    bool changed=true;
    const bool rendered = std::visit([&](const auto& view) {
        if constexpr (std::is_same_v<std::decay_t<decltype(view)>,std::monostate>) return false;
        else {
            const auto* prior=std::get_if<std::decay_t<decltype(view)>>(&presented_.view);
            if(presented_.revision && prior)return rasterizer_.renderDifference(view,*prior,row_,rows,wire_,capacity_,changed);
            return rasterizer_.render(view,row_,rows,wire_,capacity_);
        }
    },active_.view);
    if (!rendered) {failed_=true;return DisplayResult::Fault;}
    if(!changed) {
        row_+=rows;
        if(row_==240) {presented_=active_;active_.view=std::monostate{};return DisplayResult::Ok;}
        return DisplayResult::Busy;
    }
    if (display_.present({0,static_cast<int>(row_),320,static_cast<int>(rows)},wire_,320*rows*2) != DisplayResult::Ok) {
        failed_ = true; return DisplayResult::Fault;
    }
    row_ += rows; pending_ = true; submittedAt_ = now;
    return DisplayResult::Busy;
}
const HomeView* LocalPresenter::presentedHome() const {
    return std::get_if<HomeView>(&presented_.view);
}
const WifiSetupView* LocalPresenter::presentedSetup() const {
    return std::get_if<WifiSetupView>(&presented_.view);
}
} // namespace csos
