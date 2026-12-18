#include "csos/local_interaction.hpp"
#include "csos/wifi_settings.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Fifo : KeypadBus {
    std::deque<std::uint8_t> events;
    bool overflow = false;
    bool read(std::uint8_t reg, std::uint8_t& out) override {
        if(reg==2) out=overflow?8:events.empty()?0:1;
        else if(reg==3) out=static_cast<std::uint8_t>(events.size());
        else if(reg==4) { CHECK(!events.empty()); out=events.front(); events.pop_front(); }
        else out=0;
        return true;
    }
    bool write(std::uint8_t reg,std::uint8_t value) override {
        if(reg==2 && (value&8)) overflow=false;
        return true;
    }
    void tap(unsigned raw) { events.push_back(raw|0x80); events.push_back(raw); }
};
struct Path {
    Fifo fifo; Keypad keypad{fifo}; LocalKeys keys;
    Path() { CHECK(keypad.initialize()); }
    LocalKey next() { return keys.accept(cardputerKey(keypad.poll())); }
    void tap(TextEditor& editor,unsigned raw) {
        fifo.tap(raw); editor.accept(next()); editor.accept(next());
    }
};
static void queued_physical_home_input_preserves_start_then_connect() {
    Path path; HomeState state; HomeInput home;
    state.network(true); state.observeHost(HostPhase::Stopped,1,state.context());
    auto view=homeView(state,1,"network",home.focus());
    // Electrical IDs from ADV mapping: Tab=2, Enter=67.
    path.fifo.tap(2); path.fifo.tap(2); path.fifo.tap(67);
    unsigned actions=0;
    while(!path.fifo.events.empty()) {
        auto intent=home.accept(path.next(),view,state,1);
        if(intent.requested) { ++actions; CHECK(intent.action==HomeAction::StartCodespace); }
    }
    CHECK(actions==1 && home.focus()==HomeFocus::Primary);
    CHECK(state.requestStart(2));
    view=homeView(state,2,"network",home.focus()); path.fifo.tap(67);
    CHECK(!home.accept(path.next(),view,state,2).requested);
    CHECK(!home.accept(path.next(),view,state,2).requested);
    state.observeHost(HostPhase::Running,3,state.context());
    state.observeDesktop(DesktopPhase::Ready,3,state.context());
    view=homeView(state,3,"network",home.focus()); path.fifo.tap(67);
    const auto connected=home.accept(path.next(),view,state,3);
    CHECK(connected.requested && connected.action==HomeAction::ConnectDesktop);
    CHECK(!home.accept(path.next(),view,state,3).requested);
}
static void physical_ssid_and_secret_edits_use_the_official_keycaps() {
    Path path; TextEditor editor; WifiProfile draft;
    CHECK(editor.begin("",draft.ssid,sizeof draft.ssid,false));
    path.tap(editor,13); // A position, lowercase a
    path.tap(editor,5); // 1
    path.tap(editor,67); // Enter
    CHECK(editor.status()==TextEditStatus::Accepted && std::strcmp(draft.ssid,"a1")==0);
    CHECK(editor.begin("",draft.password,sizeof draft.password,true));
    path.tap(editor,7); // Aa toggle
    path.tap(editor,11); // 2 -> @
    path.tap(editor,13); // A
    CHECK(editor.visible() && std::strcmp(draft.password,"@A")==0);
    path.tap(editor,2); CHECK(editor.visible());
    path.tap(editor,7); // Aa off
    path.tap(editor,13); path.tap(editor,67);
    CHECK(editor.status()==TextEditStatus::Accepted && std::strcmp(draft.password,"@Aa")==0);
    CHECK(wifiProfileValid(draft)); // No radio/authentication claim.
}
static void physical_cancel_and_history_loss_cannot_commit_a_draft() {
    Path path; TextEditor editor; const char original[]="unchanged"; char draft[33];
    CHECK(editor.begin(original,draft,sizeof draft,true));
    path.tap(editor,13); path.tap(editor,3); path.tap(editor,1); // a, Fn, grave
    CHECK(editor.status()==TextEditStatus::Cancelled && std::strcmp(original,"unchanged")==0);
    CHECK(editor.begin(original,draft,sizeof draft,true));
    path.fifo.tap(13); editor.accept(path.next()); editor.accept(path.next());
    path.fifo.overflow=true; const auto lost=path.next();
    CHECK(lost.event.edge==KeyEdge::Reset); editor.accept(lost);
    CHECK(editor.status()==TextEditStatus::Cancelled && !path.keypad.ready());
    CHECK(path.keypad.initialize());
    CHECK(editor.begin(original,draft,sizeof draft,true)); path.tap(editor,8); // Option
    CHECK(editor.status()==TextEditStatus::Cancelled && std::strcmp(original,"unchanged")==0);
}
static void physical_typing_cannot_overflow_ssid_or_password_storage() {
    Path path; TextEditor editor;
    for(unsigned capacity:{33u,65u}) {
        std::array<char,67> buffer; buffer.fill('x');
        CHECK(editor.begin("",buffer.data()+1,capacity,true));
        for(unsigned i=0;i<80;++i) path.tap(editor,13);
        CHECK(std::strlen(editor.value())==capacity-1);
        CHECK(buffer.front()=='x' && buffer[capacity+1]=='x');
        path.tap(editor,67); CHECK(editor.status()==TextEditStatus::Accepted);
    }
}
int main() {
    queued_physical_home_input_preserves_start_then_connect();
    physical_ssid_and_secret_edits_use_the_official_keycaps();
    physical_cancel_and_history_loss_cannot_commit_a_draft();
    physical_typing_cannot_overflow_ssid_or_password_storage();
    std::puts("Local input path: 4 actual keypad/Home/editor composition scenarios passed.");
}
