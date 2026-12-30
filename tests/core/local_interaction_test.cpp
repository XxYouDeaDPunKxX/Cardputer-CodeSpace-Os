#include "csos/local_interaction.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static LocalKey press(LocalKeys& keys, Key key) {
    const auto event=keys.accept({0,key,KeyEdge::Down});
    keys.accept({0,key,KeyEdge::Up}); return event;
}
static void home_navigates_and_emits_separate_displayed_actions() {
    HomeInput input; HomeState state; LocalKeys keys;
    auto view=homeView(state,0,nullptr,input.focus());
    auto intent=input.accept(press(keys,Key::Enter),view,state,0);
    CHECK(intent.requested && intent.action==HomeAction::ChooseNetwork && intent.context==view.context);
    for(auto key:{Key::Tab,Key::Semicolon,Key::Period,Key::Comma,Key::Slash}) {
        const auto before=input.focus();
        CHECK(!input.accept(press(keys,key),view,state,0).requested);
        CHECK(input.focus()!=before);
    }
    CHECK(input.focus()==HomeFocus::Manage);
    intent=input.accept(press(keys,Key::Enter),view,state,0);
    CHECK(intent.requested && intent.action==HomeAction::Manage);
    input.accept(press(keys,Key::Tab),view,state,0);
    state.network(true); state.observeHost(HostPhase::Stopped,1,state.context());
    view=homeView(state,1,"network",input.focus());
    intent=input.accept(press(keys,Key::Enter),view,state,1);
    CHECK(intent.requested && intent.action==HomeAction::StartCodespace);
    state.requestStart(2);
    view=homeView(state,2,"network",input.focus());
    CHECK(!input.accept(press(keys,Key::Enter),view,state,2).requested);
    state.observeHost(HostPhase::Running,3,state.context());
    state.observeDesktop(DesktopPhase::Ready,3,state.context());
    view=homeView(state,3,"network",input.focus());
    intent=input.accept(press(keys,Key::Enter),view,state,3);
    CHECK(intent.requested && intent.action==HomeAction::ConnectDesktop);
}
static void stale_or_disabled_displayed_primary_cannot_be_reinterpreted() {
    HomeInput input; HomeState state; LocalKeys keys;
    state.network(true); state.observeHost(HostPhase::Stopped,1,state.context());
    auto view=homeView(state,1,"network",input.focus());
    state.observeHost(HostPhase::Running,2,state.context());
    state.observeDesktop(DesktopPhase::Ready,2,state.context());
    CHECK(!input.accept(press(keys,Key::Enter),view,state,2).requested);
    view=homeView(state,2,"network",input.focus()); view.primaryEnabled=false;
    CHECK(!input.accept(press(keys,Key::Enter),view,state,2).requested);
    view=homeView(state,2,"network",input.focus());
    state.invalidate();
    CHECK(!input.accept(press(keys,Key::Enter),view,state,3).requested);
    const auto refresh=input.accept(press(keys,Key::R),view,state,3);
    CHECK(refresh.requested && refresh.action==HomeAction::CheckStatus && refresh.context==state.context());
    const auto manage=input.accept(press(keys,Key::Option),view,state,3);
    CHECK(manage.requested && manage.action==HomeAction::Manage && manage.context==state.context());
}
static void home_ignores_releases_resets_and_duplicate_edges() {
    HomeInput input; HomeState state; LocalKeys keys;
    const auto view=homeView(state,0,nullptr,input.focus());
    CHECK(input.accept(keys.accept({0,Key::Enter,KeyEdge::Down}),view,state,0).requested);
    CHECK(!input.accept(keys.accept({0,Key::Enter,KeyEdge::Down}),view,state,0).requested);
    CHECK(!input.accept(keys.accept({0,Key::Enter,KeyEdge::Up}),view,state,0).requested);
    CHECK(!input.accept(keys.accept({0,Key::None,KeyEdge::Reset}),view,state,0).requested);
    CHECK(!input.accept(press(keys,Key::A),view,state,0).requested);
}
static void editor_accepts_a_draft_without_mutating_live_configuration() {
    const char original[]="network"; char draft[33]; TextEditor editor; LocalKeys keys;
    CHECK(editor.begin(original,draft,sizeof draft,false));
    CHECK(editor.status()==TextEditStatus::Editing && editor.visible());
    editor.accept(press(keys,Key::Minus)); editor.accept(press(keys,Key::Digit1));
    CHECK(std::strcmp(editor.value(),"network-1")==0 && std::strcmp(original,"network")==0);
    editor.accept(press(keys,Key::Enter));
    CHECK(editor.status()==TextEditStatus::Accepted);
    editor.accept(press(keys,Key::A));
    CHECK(std::strcmp(editor.value(),"network-1")==0);
}
static void editor_handles_reference_symbols_visibility_and_backspace() {
    TextEditor editor; LocalKeys keys; char draft[65];
    CHECK(editor.begin("",draft,sizeof draft,true) && editor.visible());
    editor.accept(press(keys,Key::Case));
    editor.accept(press(keys,Key::Digit2)); editor.accept(press(keys,Key::A));
    CHECK(std::strcmp(editor.value(),"@A")==0 && editor.visible());
    editor.accept(press(keys,Key::Tab)); CHECK(editor.visible());
    editor.accept(press(keys,Key::Backspace)); CHECK(std::strcmp(editor.value(),"@")==0);
    editor.accept(press(keys,Key::Tab)); CHECK(editor.visible());
    editor.accept(press(keys,Key::Backspace)); editor.accept(press(keys,Key::Backspace));
    CHECK(editor.value()[0]==0 && editor.status()==TextEditStatus::Editing);
}
static void ordinary_grave_is_text_but_fn_grave_and_option_cancel() {
    for(auto cancel:{Key::Option,Key::Grave}) {
        const char original[]="old"; char draft[10]; TextEditor editor; LocalKeys keys;
        CHECK(editor.begin(original,draft,sizeof draft,true));
        editor.accept(press(keys,Key::Grave)); CHECK(std::strcmp(editor.value(),"old`")==0);
        if(cancel==Key::Grave) editor.accept(press(keys,Key::Fn));
        editor.accept(press(keys,cancel));
        CHECK(editor.status()==TextEditStatus::Cancelled && std::strcmp(original,"old")==0);
        editor.accept(press(keys,Key::Enter)); CHECK(editor.status()==TextEditStatus::Cancelled);
    }
}
static void field_capacity_and_guard_bytes_are_preserved() {
    TextEditor editor; LocalKeys keys; std::array<char,6> buffer{'x','x','x','x','x','x'};
    CHECK(editor.begin("",buffer.data()+1,4,false));
    for(unsigned i=0;i<8;++i) editor.accept(press(keys,Key::A));
    CHECK(std::strcmp(editor.value(),"aaa")==0 && buffer.front()=='x' && buffer.back()=='x');
    editor.accept(press(keys,Key::Backspace)); editor.accept(press(keys,Key::B));
    CHECK(std::strcmp(editor.value(),"aab")==0);
    char onlyTerminator[1]; CHECK(editor.begin("",onlyTerminator,1,false));
    editor.accept(press(keys,Key::A)); CHECK(onlyTerminator[0]==0);
}
static void invalid_begin_preserves_buffers_and_the_existing_editor() {
    TextEditor editor; LocalKeys keys; char draft[8];
    CHECK(editor.begin("keep",draft,sizeof draft,false));
    char guard[4]={'x','x','x','x'};
    CHECK(!editor.begin(nullptr,guard,sizeof guard,false));
    CHECK(!editor.begin("",nullptr,4,false)); CHECK(!editor.begin("",guard,0,false));
    CHECK(!editor.begin("long",guard,sizeof guard,false));
    CHECK(!editor.begin(draft,draft,sizeof draft,false));
    CHECK(!editor.begin(draft,draft+1,7,false));
    CHECK(std::strcmp(editor.value(),"keep")==0 && editor.status()==TextEditStatus::Editing);
    CHECK(guard[0]=='x' && guard[3]=='x');
    editor.accept(press(keys,Key::Enter)); CHECK(editor.status()==TextEditStatus::Accepted);
}
static void reset_cancels_without_replaying_or_accepting_lost_input() {
    TextEditor editor; LocalKeys keys; char draft[8];
    CHECK(editor.begin("a",draft,sizeof draft,true));
    editor.accept(keys.accept({0,Key::B,KeyEdge::Down}));
    editor.accept(keys.accept({0,Key::B,KeyEdge::Down}));
    editor.accept(keys.accept({0,Key::B,KeyEdge::Up}));
    CHECK(std::strcmp(editor.value(),"ab")==0);
    editor.accept(keys.accept({0,Key::None,KeyEdge::Reset}));
    CHECK(editor.status()==TextEditStatus::Cancelled);
    editor.accept(press(keys,Key::Enter)); CHECK(editor.status()==TextEditStatus::Cancelled);
}
int main() {
    home_navigates_and_emits_separate_displayed_actions();
    stale_or_disabled_displayed_primary_cannot_be_reinterpreted();
    home_ignores_releases_resets_and_duplicate_edges();
    editor_accepts_a_draft_without_mutating_live_configuration();
    editor_handles_reference_symbols_visibility_and_backspace();
    ordinary_grave_is_text_but_fn_grave_and_option_cancel();
    field_capacity_and_guard_bytes_are_preserved();
    invalid_begin_preserves_buffers_and_the_existing_editor();
    reset_cancels_without_replaying_or_accepting_lost_input();
    std::puts("Local interaction: 9 Home/draft-edit scenarios passed.");
}
