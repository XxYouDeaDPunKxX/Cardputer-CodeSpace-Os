#include "csos/local_keys.hpp"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;

static KeyEvent down(Key key, std::uint8_t source=0) { return {source,key,KeyEdge::Down}; }
static KeyEvent up(Key key, std::uint8_t source=0) { return {source,key,KeyEdge::Up}; }

static void official_primary_and_shifted_keycaps_match_all_positions() {
    // Independent fixture from the pinned official 4x14 US keycap chart.
    const char primary[4][15]={"`1234567890-=\0","\0qwertyuiop[]\\","\0\0asdfghjkl;'\0","\0\0\0zxcvbnm,./ "};
    const char shifted[4][15]={"~!@#$%^&*()_+\0","\0QWERTYUIOP{}|","\0\0ASDFGHJKL:\"\0","\0\0\0ZXCVBNM<>? "};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<14;++column) {
        const auto press=cardputerKey({KeypadKind::Pressed,static_cast<std::uint8_t>(column),static_cast<std::uint8_t>(row)});
        const auto release=cardputerKey({KeypadKind::Released,static_cast<std::uint8_t>(column),static_cast<std::uint8_t>(row)});
        CHECK(press.edge==KeyEdge::Down && press.key!=Key::None && press.source==0);
        CHECK(release.edge==KeyEdge::Up && release.key==press.key);
        LocalKeys plain;
        CHECK(plain.accept(press).text==primary[row][column]);
        CHECK(plain.accept(release).text==0);
        if(primary[row][column]) {
            LocalKeys capital;
            capital.accept(down(Key::Case)); capital.accept(up(Key::Case));
            CHECK(capital.accept(press).text==shifted[row][column]);
        }
    }
}
static void physical_controls_have_named_identities() {
    CHECK(cardputerKey({KeypadKind::Pressed,13,0}).key==Key::Backspace);
    CHECK(cardputerKey({KeypadKind::Pressed,0,1}).key==Key::Tab);
    CHECK(cardputerKey({KeypadKind::Pressed,0,2}).key==Key::Fn);
    CHECK(cardputerKey({KeypadKind::Pressed,1,2}).key==Key::Case);
    CHECK(cardputerKey({KeypadKind::Pressed,13,2}).key==Key::Enter);
    CHECK(cardputerKey({KeypadKind::Pressed,0,3}).key==Key::Control);
    CHECK(cardputerKey({KeypadKind::Pressed,1,3}).key==Key::Option);
    CHECK(cardputerKey({KeypadKind::Pressed,2,3}).key==Key::Alt);
}
static void empty_invalid_and_not_ready_samples_never_fabricate_keys() {
    for(auto kind:{KeypadKind::Empty,KeypadKind::Invalid,KeypadKind::NotReady})
        CHECK(cardputerKey({kind,1,1}).edge==KeyEdge::None);
    CHECK(cardputerKey({KeypadKind::Pressed,14,0}).edge==KeyEdge::None);
    CHECK(cardputerKey({KeypadKind::Released,0,4}).edge==KeyEdge::None);
    const auto lost=cardputerKey({KeypadKind::Reset});
    CHECK(lost.edge==KeyEdge::Reset && lost.key==Key::None);
}
static void duplicate_edges_do_not_toggle_or_repeat() {
    LocalKeys keys;
    CHECK(keys.accept(down(Key::Fn)).fn);
    CHECK(keys.accept(down(Key::Fn)).event.edge==KeyEdge::None);
    CHECK(keys.accept(up(Key::Fn)).fn);
    CHECK(keys.accept(up(Key::Fn)).event.edge==KeyEdge::None);
    CHECK(!keys.accept(down(Key::Fn)).fn);
    CHECK(keys.accept(down(Key::A)).text=='a');
    CHECK(keys.accept(down(Key::A)).event.edge==KeyEdge::None);
    CHECK(keys.accept(up(Key::A)).event.edge==KeyEdge::Up);
}
static void case_and_fn_are_sticky_while_control_and_alt_are_held() {
    LocalKeys keys;
    CHECK(keys.accept(down(Key::Case)).uppercase);
    CHECK(keys.accept(up(Key::Case)).uppercase);
    CHECK(keys.accept(down(Key::Control)).control);
    CHECK(keys.accept(down(Key::Alt)).alt);
    const auto letter=keys.accept(down(Key::R));
    CHECK(letter.text=='R' && letter.uppercase && letter.control && letter.alt);
    CHECK(!keys.accept(up(Key::Control)).control);
    CHECK(!keys.accept(up(Key::Alt)).alt);
    keys.accept(down(Key::Fn)); keys.accept(up(Key::Fn));
    const auto symbol=keys.accept(down(Key::Digit9));
    CHECK(symbol.text=='(' && symbol.fn && symbol.uppercase);
}
static void reset_clears_held_state_without_replaying_keys() {
    LocalKeys keys;
    keys.accept(down(Key::Case)); keys.accept(up(Key::Case));
    keys.accept(down(Key::Control)); keys.accept(down(Key::Alt)); keys.accept(down(Key::A));
    const auto lost=keys.accept({0,Key::None,KeyEdge::Reset});
    CHECK(lost.event.edge==KeyEdge::Reset && !lost.control && !lost.alt && lost.uppercase && lost.text==0);
    CHECK(keys.accept(up(Key::A)).event.edge==KeyEdge::None);
    CHECK(keys.accept(down(Key::A)).text=='A');
}
static void a_source_cannot_mutate_another_sources_state() {
    LocalKeys builtin, auxiliary(7);
    CHECK(auxiliary.accept(down(Key::Control,7)).control);
    CHECK(builtin.accept(down(Key::Case,7)).event.edge==KeyEdge::None);
    CHECK(builtin.accept(down(Key::A)).text=='a');
    CHECK(auxiliary.accept({0,Key::None,KeyEdge::Reset}).event.edge==KeyEdge::None);
    const auto own=auxiliary.accept(down(Key::A,7));
    CHECK(own.event.source==7 && own.control && own.text=='a');
}
static void malformed_key_events_are_ignored() {
    LocalKeys keys;
    CHECK(keys.accept(down(Key::None)).event.edge==KeyEdge::None);
    CHECK(keys.accept(down(Key::Count)).event.edge==KeyEdge::None);
    CHECK(keys.accept({0,Key::A,static_cast<KeyEdge>(255)}).event.edge==KeyEdge::None);
    CHECK(keys.accept(up(Key::A)).event.edge==KeyEdge::None);
}
int main() {
    official_primary_and_shifted_keycaps_match_all_positions();
    physical_controls_have_named_identities();
    empty_invalid_and_not_ready_samples_never_fabricate_keys();
    duplicate_edges_do_not_toggle_or_repeat();
    case_and_fn_are_sticky_while_control_and_alt_are_held();
    reset_clears_held_state_without_replaying_keys();
    a_source_cannot_mutate_another_sources_state();
    malformed_key_events_are_ignored();
    std::puts("Local keys: 8 source-backed scenarios passed (all 56 keycaps, primary/shifted).");
}
