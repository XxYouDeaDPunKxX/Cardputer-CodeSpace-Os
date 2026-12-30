#include "csos/local_navigation.hpp"
#include "csos/local_navigation_view.hpp"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Path {
    LocalNavigation nav; LocalKeys keys; MenuContext current{17,true,true,true};
    MenuSnapshot shown{};
    void show() { shown=nav.snapshot(current); }
    LocalCommand press(Key key,bool redraw=true) {
        if(redraw) show();
        const auto command=nav.accept(keys.accept({0,key,KeyEdge::Down}),shown,current);
        nav.accept(keys.accept({0,key,KeyEdge::Up}),shown,current); return command;
    }
    void select(unsigned i) { for(unsigned n=0;n<i;++n) press(Key::Tab); }
};
static void quick_controls_are_direct_independent_requested_intents() {
    Path p; p.nav.open(true); CHECK(p.nav.page()==MenuPage::Quick);
    const LocalAction expected[]{LocalAction::SetCapture,LocalAction::SetPlayback};
    for(unsigned i=0;i<2;++i) CHECK(p.nav.item(i,p.current).action==expected[i]);
    auto mic=p.press(Key::Enter);
    CHECK(mic.action==LocalAction::SetCapture && mic.value && mic.context==17 && !mic.confirmed);
    p.nav.open(true); p.select(1); p.current.playbackWanted=true; p.show();
    p.current.playbackWanted=false; // Source AudioToggle uses CURRENT requested state.
    auto playback=p.press(Key::Enter,false);
    CHECK(playback.action==LocalAction::SetPlayback && playback.value);
}
static void whole_command_inventory_is_reachable_from_local_roots() {
    std::array<bool,static_cast<unsigned>(LocalAction::Count)> found{};
    MenuContext context{1,true,true,true};
    auto visit=[&](auto&& self,LocalNavigation nav,unsigned depth)->void {
        CHECK(depth<5);
        for(unsigned i=0;i<nav.count();++i) {
            const auto row=nav.item(i,context);
            if(row.action!=LocalAction::None) found[static_cast<unsigned>(row.action)]=true;
            if(row.child==MenuPage::Closed) continue;
            LocalNavigation child=nav; LocalKeys keys;
            const MenuSnapshot displayed=child.snapshot(context);
            for(unsigned n=0;n<i;++n) {
                child.accept(keys.accept({0,Key::Tab,KeyEdge::Down}),displayed,context);
                child.accept(keys.accept({0,Key::Tab,KeyEdge::Up}),displayed,context);
            }
            child.accept(keys.accept({0,Key::Enter,KeyEdge::Down}),displayed,context);
            self(self,child,depth+1);
        }
    };
    LocalNavigation nav; nav.open(false); visit(visit,nav,0);
    nav.open(true); visit(visit,nav,0);
    // Executing LocalControls menu actions plus accepted fresh setup/tools.
    // A keyboard capability does not automatically belong in a local menu.
    const LocalAction menuActions[]{LocalAction::Network,LocalAction::GithubAccess,LocalAction::ServiceAccess,
        LocalAction::DesktopAccess,LocalAction::CheckStatus,LocalAction::HudBrightness,LocalAction::TftBrightness,
        LocalAction::BlankTft,LocalAction::Quality,LocalAction::Fps,LocalAction::Cursor,LocalAction::Monitor,
        LocalAction::Refresh,LocalAction::Calibrate,LocalAction::DeviceInfo,LocalAction::SetPlayback,
        LocalAction::SetCapture,LocalAction::Volume,LocalAction::MicGain,LocalAction::OutputGain,
        LocalAction::StartCodespace,LocalAction::StopCodespace,LocalAction::Disconnect,LocalAction::SuperTap,
        LocalAction::SuperNext,LocalAction::Guide,LocalAction::Diagnostics,LocalAction::Events,LocalAction::Measures};
    for(unsigned i=1;i<found.size();++i) {
        const bool expected=std::find(std::begin(menuActions),std::end(menuActions),static_cast<LocalAction>(i))!=std::end(menuActions);
        CHECK(found[i]==expected);
    }
}
static void back_restores_the_parent_focus_and_option_or_reset_cancel() {
    Path p; p.nav.open(false); p.select(2); p.press(Key::Enter);
    CHECK(p.nav.page()==MenuPage::Audio); p.select(3); p.press(Key::Grave);
    CHECK(p.nav.page()==MenuPage::Tools && p.nav.selection()==2);
    p.press(Key::Option); CHECK(p.nav.page()==MenuPage::Tools); // raw down is not the resolved Opt gesture
    p.nav.close(); CHECK(p.nav.page()==MenuPage::Closed);
    p.nav.open(true); p.show();
    CHECK(p.nav.accept(p.keys.accept({0,Key::None,KeyEdge::Reset}),p.shown,p.current).action==LocalAction::None);
    CHECK(p.nav.page()==MenuPage::Closed);
}
static void stop_confirmation_requires_a_transferred_current_page_and_explicit_choice() {
    Path p; p.nav.open(false); p.select(3); p.press(Key::Enter);
    CHECK(p.nav.page()==MenuPage::Codespace); p.select(2); p.show();
    CHECK(p.press(Key::Enter,false).action==LocalAction::None && p.nav.page()==MenuPage::Confirm);
    CHECK(p.press(Key::Enter,false).action==LocalAction::None && p.nav.page()==MenuPage::Confirm);
    p.show(); const auto stop=p.press(Key::Enter,false);
    CHECK(stop.action==LocalAction::StopCodespace && stop.confirmed && stop.context==17);
    CHECK(p.nav.page()==MenuPage::Closed);
}
static void stale_context_cannot_confirm_or_reinterpret_an_action() {
    Path p; p.nav.open(true); p.select(4); p.press(Key::Enter);
    CHECK(p.nav.page()==MenuPage::Confirm); p.show(); ++p.current.generation;
    CHECK(p.press(Key::Enter,false).action==LocalAction::None && p.nav.page()!=MenuPage::Confirm);
    p.nav.open(true); p.show(); ++p.current.generation;
    CHECK(p.press(Key::Enter,false).action==LocalAction::None);
}
static void current_permissions_gate_remote_and_lifecycle_commands() {
    Path p; p.nav.open(true); p.select(1); p.show(); p.current.inSession=false;
    CHECK(p.press(Key::Enter,false).action==LocalAction::None);
    p.nav.open(false); p.select(3); p.press(Key::Enter); p.select(1); p.show(); p.current.canStart=false;
    CHECK(p.press(Key::Enter,false).action==LocalAction::None);
    p.nav.open(false); p.select(0); p.press(Key::Enter); p.current.inSession=false;
    CHECK(p.press(Key::Enter).action==LocalAction::Network); // configuration still usable offline
}
static void rapid_keyboard_focus_does_not_wait_for_a_paint_per_key() {
    Path p; p.nav.open(true); p.show(); p.press(Key::Tab,false);
    CHECK(p.press(Key::Enter,false).action==LocalAction::SetPlayback);
}
static void old_confirmation_cannot_confirm_a_different_operation_on_the_same_context() {
    Path p; p.nav.open(false); p.select(3); p.press(Key::Enter); p.select(2); p.press(Key::Enter);
    CHECK(p.nav.confirmation()==LocalAction::StopCodespace); p.show(); const auto old=p.shown;
    p.press(Key::Grave); p.press(Key::Tab); p.press(Key::Enter);
    CHECK(p.nav.confirmation()==LocalAction::Disconnect);
    p.shown=old;
    CHECK(p.press(Key::Enter,false).action==LocalAction::None && p.nav.page()==MenuPage::Confirm);
    p.nav.close(); p.nav.open(false); p.show(); const auto oldRoot=p.shown;
    p.nav.close(); p.nav.open(false); p.shown=oldRoot; p.press(Key::Enter,false);
    CHECK(p.nav.page()==MenuPage::Tools);
}
static void audio_levels_keep_comma_slash_and_enter_increment_behavior() {
    Path p; p.nav.open(false); p.select(2); p.press(Key::Enter);
    CHECK(p.nav.page()==MenuPage::Audio);
    CHECK(p.press(Key::Slash).action==LocalAction::None); // Playback is a toggle, not a level.
    p.press(Key::Tab); CHECK(p.press(Key::Comma).action==LocalAction::None);
    p.press(Key::Tab);
    const LocalAction levels[]{LocalAction::Volume,LocalAction::MicGain,LocalAction::OutputGain};
    for(auto level:levels) {
        auto up=p.press(Key::Slash); CHECK(up.action==level && up.adjustment==Adjustment::Increase);
        auto down=p.press(Key::Comma); CHECK(down.action==level && down.adjustment==Adjustment::Decrease);
        auto enter=p.press(Key::Enter); CHECK(enter.action==level && enter.adjustment==Adjustment::Increase);
        p.press(Key::Tab);
    }
    CHECK(p.nav.page()==MenuPage::Audio);
}
static void session_only_settings_and_start_keep_reference_permissions() {
    Path p; p.current.inSession=false; p.nav.open(false); p.select(1); p.press(Key::Enter);
    p.select(3); CHECK(p.nav.item(p.nav.selection(),p.current).action==LocalAction::Quality);
    CHECK(p.press(Key::Enter).action==LocalAction::None);
    p.press(Key::Tab); CHECK(p.nav.item(p.nav.selection(),p.current).action==LocalAction::Fps);
    CHECK(p.press(Key::Enter).action==LocalAction::None);
    p.nav.open(false); p.select(3); p.press(Key::Enter); p.select(1);
    p.current.inSession=true; p.current.canStart=true;
    CHECK(p.press(Key::Enter).action==LocalAction::None);
}
static void super_actions_leave_local_menu_for_the_next_remote_key() {
    for(unsigned index:{4u,5u}) {
        Path p; p.nav.open(false); p.select(3); p.press(Key::Enter); p.select(index);
        const auto command=p.press(Key::Enter);
        CHECK(command.action==(index==4?LocalAction::SuperTap:LocalAction::SuperNext));
        CHECK(p.nav.page()==MenuPage::Closed);
    }
}
static void source_light_adjustment_uses_its_own_page_and_original_keys() {
    for(unsigned target:{0u,1u}) {
        Path p;p.nav.open(false);p.select(1);p.press(Key::Enter);p.select(target);
        CHECK(p.press(Key::Enter).action==LocalAction::None && p.nav.page()==MenuPage::Light);
        const auto action=target?LocalAction::HudBrightness:LocalAction::TftBrightness;
        CHECK(p.nav.lightTarget()==action);
        // The preceding list identity cannot apply a light change.
        CHECK(p.press(Key::Slash,false).action==LocalAction::None);
        for(auto key:{Key::Slash,Key::Period,Key::Equal}) {
            const auto command=p.press(key);CHECK(command.action==action && command.adjustment==Adjustment::Increase);
        }
        for(auto key:{Key::Comma,Key::Semicolon,Key::Minus}) {
            const auto command=p.press(key);CHECK(command.action==action && command.adjustment==Adjustment::Decrease);
        }
        CHECK(p.press(Key::Enter).action==LocalAction::None);
        p.press(Key::Grave);CHECK(p.nav.page()==MenuPage::Screens && p.nav.selection()==target);
        p.press(Key::Enter);p.nav.close();CHECK(p.nav.page()==MenuPage::Closed);
    }
}
static void calibration_leaves_the_menu_only_before_linux() {
    Path p;p.current.inSession=false;p.nav.open(false);p.select(1);p.press(Key::Enter);p.select(8);
    CHECK(p.nav.item(8,p.current).enabled);
    CHECK(p.press(Key::Enter).action==LocalAction::Calibrate && p.nav.page()==MenuPage::Closed);
    p.nav.open(false);p.select(1);p.press(Key::Enter);p.select(8);p.current.inSession=true;
    CHECK(!p.nav.item(8,p.current).enabled && p.press(Key::Enter).action==LocalAction::None);
}
static void source_microphone_trace_is_developer_only_and_requires_active_capture() {
    Path p;p.nav.open(true);p.select(2);p.press(Key::Enter);
    CHECK(p.nav.page()==MenuPage::Audio && p.nav.count()==5);
    p.nav=LocalNavigation(true);p.current.inSession=false;p.nav.open(false);p.select(2);p.press(Key::Enter);
    CHECK(p.nav.count()==5); // Source diagnostic row belongs only to the session HUD.
    p.current.inSession=true;p.nav.open(true);p.select(2);p.press(Key::Enter);
    CHECK(p.nav.count()==6 && std::strcmp(p.nav.item(5,p.current).label,"Save test to PC")==0);
    CHECK(p.nav.item(5,p.current).enabled);
    p.select(5);auto inactive=p.press(Key::Enter);
    CHECK(inactive.action==LocalAction::SetMicrophoneTrace && !inactive.value);
    p.current.captureWanted=true;
    p.current.captureActive=true;
    CHECK(p.press(Key::Slash).action==LocalAction::None);
    auto start=p.press(Key::Enter);CHECK(start.action==LocalAction::SetMicrophoneTrace && start.value);
    p.current.traceWanted=true;
    auto frame=menuView(p.nav,p.current);
    applyAudioMenuStatus(frame,{true,true,true,false,6,1,11,0});
    CHECK(std::strcmp(frame.rows[3].label,"Save test to PC")==0 && std::strcmp(frame.rows[3].detail,"On")==0);
    auto stop=p.press(Key::Enter);CHECK(stop.action==LocalAction::SetMicrophoneTrace && !stop.value);
    p.current.captureWanted=false;CHECK(!p.press(Key::Enter).value);
    p.current.captureWanted=true;p.current.inSession=false;
    CHECK(p.press(Key::Enter).action==LocalAction::None);
    p.current.inSession=true;p.press(Key::Tab);p.press(Key::Tab);
    frame=menuView(p.nav,p.current);applyAudioMenuStatus(frame,{true,true,true,false,6,1,11,5});
    CHECK(frame.rows[1].action==LocalAction::SetCapture && std::strcmp(frame.rows[1].label,"Microphone")==0 && std::strcmp(frame.rows[1].detail,"Trace unavailable")==0);
}
int main() {
    source_microphone_trace_is_developer_only_and_requires_active_capture();
    calibration_leaves_the_menu_only_before_linux();
    source_light_adjustment_uses_its_own_page_and_original_keys();
    quick_controls_are_direct_independent_requested_intents();
    whole_command_inventory_is_reachable_from_local_roots();
    back_restores_the_parent_focus_and_option_or_reset_cancel();
    stop_confirmation_requires_a_transferred_current_page_and_explicit_choice();
    stale_context_cannot_confirm_or_reinterpret_an_action();
    current_permissions_gate_remote_and_lifecycle_commands();
    rapid_keyboard_focus_does_not_wait_for_a_paint_per_key();
    old_confirmation_cannot_confirm_a_different_operation_on_the_same_context();
    audio_levels_keep_comma_slash_and_enter_increment_behavior();
    session_only_settings_and_start_keep_reference_permissions();
    super_actions_leave_local_menu_for_the_next_remote_key();
    std::puts("Local navigation: 14 whole-inventory/context/confirmation/adjustment/developer-trace scenarios passed.");
}
