#include "csos/local_navigation.hpp"
namespace csos {
namespace {
using Page = MenuPage;
using Action = LocalAction;
struct Entry { const char* label; Page child = Page::Closed; Action action = Action::None; };
constexpr Entry quick[]{
    {"Microphone",Page::Closed,Action::SetCapture},
    {"Playback",Page::Closed,Action::SetPlayback},
    {"Audio levels",Page::Audio}, {"Tools",Page::Tools},
    {"Disconnect",Page::Closed,Action::Disconnect},
};
constexpr Entry tools[]{
    {"Network and access",Page::Access}, {"Screens and controls",Page::Screens},
    {"Audio",Page::Audio}, {"Codespace",Page::Codespace}, {"Help and status",Page::Help},
};
constexpr Entry access[]{
    {"Wi-Fi networks",Page::Closed,Action::Network}, {"GitHub access",Page::Closed,Action::GithubAccess},
    {"Remote service access",Page::Closed,Action::ServiceAccess}, {"Desktop access",Page::Closed,Action::DesktopAccess},
    {"Check connection",Page::Closed,Action::CheckStatus},
};
constexpr Entry screens[]{
    {"TFT brightness",Page::Closed,Action::TftBrightness}, {"Cardputer brightness",Page::Closed,Action::HudBrightness},
    {"TFT light on/off",Page::Closed,Action::BlankTft}, {"Video quality",Page::Closed,Action::Quality},
    {"FPS limit",Page::Closed,Action::Fps}, {"Cursor",Page::Closed,Action::Cursor},
    {"Monitor",Page::Closed,Action::Monitor}, {"Refresh image",Page::Closed,Action::Refresh},
    {"Calibrate touch",Page::Closed,Action::Calibrate}, {"Device information",Page::Closed,Action::DeviceInfo},
};
constexpr Entry audio[]{
    {"Playback",Page::Closed,Action::SetPlayback}, {"Microphone",Page::Closed,Action::SetCapture},
    {"Volume",Page::Closed,Action::Volume}, {"Microphone gain",Page::Closed,Action::MicGain},
    {"Output gain",Page::Closed,Action::OutputGain},
};
constexpr Entry codespace[]{
    {"Check status",Page::Closed,Action::CheckStatus}, {"Start Codespace",Page::Closed,Action::StartCodespace},
    {"Stop Codespace",Page::Closed,Action::StopCodespace}, {"Disconnect",Page::Closed,Action::Disconnect},
    {"Linux / Super key",Page::Closed,Action::SuperTap}, {"Super + next key",Page::Closed,Action::SuperNext},
};
constexpr Entry help[]{
    {"Guide",Page::Closed,Action::Guide}, {"Diagnostics",Page::Closed,Action::Diagnostics},
    {"Events",Page::Closed,Action::Events}, {"Device and session measures",Page::Closed,Action::Measures},
    {"Device information",Page::Closed,Action::DeviceInfo},
};
constexpr Entry bleTest[]{
    {"Start controller",Page::Closed,Action::BleTrialStart},
    {"Scan 15 s",Page::Closed,Action::BleTrialScan},
    {"Stop controller",Page::Closed,Action::BleTrialStop},
};
struct Entries { const Entry* data = nullptr; unsigned count = 0; };
template<unsigned N> constexpr Entries entries(const Entry (&rows)[N]) { return {rows,N}; }
Entries entries(Page page) {
    switch (page) {
    case Page::Quick: return entries(quick); case Page::Tools: return entries(tools);
    case Page::Access: return entries(access); case Page::Screens: return entries(screens);
    case Page::Audio: return entries(audio); case Page::Codespace: return entries(codespace);
    case Page::Help: return entries(help);
    case Page::BleTest: return entries(bleTest);
    default: return {};
    }
}
bool allowed(Action action,const MenuContext& current) {
    switch (action) {
    case Action::None: return false;
    case Action::StartCodespace: return current.canStart && !current.inSession;
    case Action::Calibrate: return !current.inSession;
    case Action::SetMicrophoneTrace: return current.inSession;
    case Action::BleTrialStart:
        return current.inSession && (current.bleTrial.phase==BleTrialPhase::Off || current.bleTrial.phase==BleTrialPhase::StartFailed);
    case Action::BleTrialScan: return current.inSession && current.bleTrial.phase==BleTrialPhase::On;
    case Action::BleTrialStop:
        return current.inSession && current.bleTrial.phase!=BleTrialPhase::Off &&
            current.bleTrial.phase!=BleTrialPhase::StartFailed && current.bleTrial.phase!=BleTrialPhase::RestartRequired;
    case Action::StopCodespace: return current.canStop;
    case Action::BlankTft: case Action::Cursor: case Action::Monitor: case Action::Quality: case Action::Fps:
    case Action::Refresh: case Action::SetPlayback: case Action::SetCapture: case Action::Volume:
    case Action::MicGain: case Action::OutputGain: case Action::Disconnect: case Action::SuperTap:
    case Action::SuperNext:
        return current.inSession;
    case Action::Count: return false;
    default: return true;
    }
}
bool audioLevel(Action action) { return action==Action::Volume || action==Action::MicGain || action==Action::OutputGain; }
} // namespace

void LocalNavigation::open(bool inSession) {
    close(); page_ = inSession ? Page::Quick : Page::Tools;
}
void LocalNavigation::close() {
    advanceRevision();
    page_ = Page::Closed; selection_ = depth_ = 0;
    confirmation_ = Action::None; confirmationContext_ = 0;
    lightTarget_=Action::None;
}
void LocalNavigation::back() {
    if (!depth_) { close(); return; }
    const auto parent = parents_[--depth_];
    advanceRevision();
    page_ = parent.page; selection_ = parent.selection;
    confirmation_ = Action::None; confirmationContext_ = 0;
    lightTarget_=Action::None;
}
unsigned LocalNavigation::count() const {
    const bool sessionRoot=depth_ && parents_[0].page==Page::Quick;
    return entries(page_).count+(page_==Page::Audio && microphoneTrace_ && sessionRoot?1:0)
        +(page_==Page::Quick && bleTrial_?1:0);
}
MenuItem LocalNavigation::item(unsigned index,const MenuContext& current) const {
    if (index >= count()) return {};
    if(page_==Page::Quick && index==entries(quick).count)return {"BLE test",Page::BleTest,Action::None,current.inSession};
    if(page_==Page::Audio && index==entries(audio).count)
        return {"Save test to PC",Page::Closed,Action::SetMicrophoneTrace,allowed(Action::SetMicrophoneTrace,current)};
    const auto& entry = entries(page_).data[index];
    return {entry.label,entry.child,entry.action,entry.child != Page::Closed || allowed(entry.action,current)};
}
LocalCommand LocalNavigation::choose(unsigned index,const MenuSnapshot& displayed,const MenuContext& current) {
    if(page_==Page::Closed || page_==Page::Confirm || page_==Page::Light || index>=count() || current.inSession ||
       displayed.page!=page_ || displayed.navigation!=revision_ || displayed.context.generation!=current.generation)return {};
    selection_=index;LocalKey enter;enter.event={0,Key::Enter,KeyEdge::Down};return accept(enter,displayed,current);
}
LocalCommand LocalNavigation::accept(const LocalKey& key,const MenuSnapshot& displayed,const MenuContext& current) {
    if (page_ == Page::Closed) return {};
    if (page_ == Page::Confirm && confirmationContext_ != current.generation) { back(); return {}; }
    if (key.event.edge == KeyEdge::Reset) { close(); return {}; }
    if (key.event.edge != KeyEdge::Down) return {};
    if (key.event.key == Key::Option) return {}; // Resolved by the existing tap/hold gesture owner.
    if (key.event.key == Key::Grave) { back(); return {}; }
    if (page_ == Page::Confirm) {
        if (key.event.key != Key::Enter || displayed.page != page_ || displayed.navigation != revision_
            || displayed.context.generation != current.generation || !allowed(confirmation_,current)) return {};
        const auto action = confirmation_; close();
        return {action,current.generation,false,true};
    }
    if(page_==Page::Light) {
        if(displayed.page!=page_ || displayed.navigation!=revision_ || displayed.context.generation!=current.generation)return {};
        const auto code=key.event.key;
        const bool increase=code==Key::Slash || code==Key::Period || code==Key::Equal;
        const bool decrease=code==Key::Comma || code==Key::Semicolon || code==Key::Minus;
        if(!increase && !decrease)return {};
        return {lightTarget_,current.generation,false,false,increase?Adjustment::Increase:Adjustment::Decrease};
    }
    const unsigned total = count();
    if (!total) return {};
    if (key.event.key == Key::Tab || key.event.key == Key::Period) { selection_ = (selection_ + 1) % total; return {}; }
    if (key.event.key == Key::Semicolon) { selection_ = (selection_ + total - 1) % total; return {}; }
    const bool adjust = page_==Page::Audio && (key.event.key==Key::Comma || key.event.key==Key::Slash);
    if ((key.event.key != Key::Enter && !adjust) || displayed.page != page_ || displayed.navigation != revision_
        || displayed.context.generation != current.generation) return {};
    const auto selected = item(selection_,current);
    if (!selected.enabled) return {};
    if(selected.action==Action::HudBrightness || selected.action==Action::TftBrightness) {
        if(depth_==sizeof parents_/sizeof *parents_)return {};
        parents_[depth_++]={page_,selection_};advanceRevision();
        page_=Page::Light;lightTarget_=selected.action;selection_=0;return {};
    }
    if (adjust || (page_==Page::Audio && audioLevel(selected.action))) {
        if (!audioLevel(selected.action)) return {};
        return {selected.action,current.generation,false,false,
                key.event.key==Key::Comma ? Adjustment::Decrease : Adjustment::Increase};
    }
    if (selected.child != Page::Closed || selected.action == Action::StopCodespace || selected.action == Action::Disconnect) {
        if (depth_ == sizeof parents_ / sizeof *parents_) return {};
        parents_[depth_++] = {page_,selection_};
        advanceRevision();
        if (selected.child != Page::Closed) page_ = selected.child;
        else { page_ = Page::Confirm; confirmation_ = selected.action; confirmationContext_ = current.generation; }
        selection_ = 0; return {};
    }
    bool value = false;
    if (selected.action == Action::SetPlayback) value = !current.playbackWanted;
    else if (selected.action == Action::SetCapture) value = !current.captureWanted;
    else if (selected.action == Action::SetMicrophoneTrace) value = current.captureActive && current.captureWanted && !current.traceWanted;
    if (selected.action == Action::SuperTap || selected.action == Action::SuperNext || selected.action == Action::Calibrate) close();
    // Keep focus/page for repeated adjustments; effects belong to their owner.
    return {selected.action,current.generation,value,false};
}
} // namespace csos
