#pragma once
#include "csos/local_keys.hpp"
#include "csos/ble_trial_status.hpp"

namespace csos {
enum class MenuPage : std::uint8_t { Closed, Quick, Tools, Access, Screens, Audio, Codespace, Help, Confirm, Light, BleTest };
enum class LocalAction : std::uint8_t {
    None, Network, GithubAccess, ServiceAccess, DesktopAccess, CheckStatus,
    HudBrightness, TftBrightness, BlankTft, Quality, Fps, Cursor, Monitor, Refresh,
    Calibrate, DeviceInfo, SetPlayback, SetCapture, Volume, MicGain,
    OutputGain, StartCodespace, StopCodespace, Disconnect, SuperTap, SuperNext,
    Guide, Diagnostics, Events, Measures, SetMicrophoneTrace, BleTrialStart, BleTrialScan, BleTrialStop, Count,
};
struct MenuContext {
    std::uint32_t generation = 0;
    // The remote session owns display/input through teardown, not merely a
    // running Codespace or an endpoint that has passed a readiness check.
    bool inSession = false, canStart = false, canStop = false;
    bool playbackWanted = false, captureWanted = false;
    bool captureActive = false, traceWanted = false;
    BleTrialStatus bleTrial{};
};
struct MenuSnapshot {
    MenuPage page = MenuPage::Closed;
    MenuContext context{};
    std::uint32_t navigation = 0;
};
enum class Adjustment : std::int8_t { None=0, Decrease=-1, Increase=1 };
struct LocalCommand {
    LocalAction action = LocalAction::None;
    std::uint32_t context = 0;
    // value is the next requested playback/capture state; other effects use
    // their action identity and, for audio levels, the signed adjustment.
    bool value = false, confirmed = false;
    Adjustment adjustment = Adjustment::None;
};
struct MenuItem {
    const char* label = "";
    MenuPage child = MenuPage::Closed;
    LocalAction action = LocalAction::None;
    bool enabled = false;
};
class LocalNavigation {
public:
    explicit LocalNavigation(bool developerMicrophoneTrace=false, bool developerBleTrial=false)
        :microphoneTrace_(developerMicrophoneTrace),bleTrial_(developerBleTrial) {}
    // During a session, the input owner calls open only for Opt's resolved
    // 1000ms Open gesture. The short Cycle gesture never opens a menu.
    void open(bool inSession);
    void close();
    LocalCommand accept(const LocalKey&,const MenuSnapshot& displayed,const MenuContext& current);
    LocalCommand choose(unsigned index,const MenuSnapshot& displayed,const MenuContext& current);
    MenuPage page() const { return page_; }
    unsigned selection() const { return selection_; }
    unsigned count() const;
    MenuItem item(unsigned index,const MenuContext&) const;
    LocalAction confirmation() const { return confirmation_; }
    LocalAction lightTarget() const { return lightTarget_; }
    MenuSnapshot snapshot(const MenuContext& context) const { return {page_,context,revision_}; }
private:
    void advanceRevision() { if (++revision_ == 0) ++revision_; }
    void back();
    struct Parent { MenuPage page = MenuPage::Closed; unsigned selection = 0; } parents_[4]{};
    MenuPage page_ = MenuPage::Closed;
    unsigned selection_ = 0, depth_ = 0;
    LocalAction confirmation_ = LocalAction::None;
    LocalAction lightTarget_ = LocalAction::None;
    bool microphoneTrace_=false;
    bool bleTrial_=false;
    std::uint32_t confirmationContext_ = 0, revision_ = 0;
};
} // namespace csos
