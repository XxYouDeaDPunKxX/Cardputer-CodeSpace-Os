#include "csos/access_setup.hpp"
#include "csos/session_state.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> bytes,pending; unsigned writes=0; bool fail=false;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=bytes.size(); if(!size) return BlobResult::Missing;
        CHECK(size<=capacity); std::copy(bytes.begin(),bytes.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* in,std::size_t size) override { ++writes; pending.assign(in,in+size); return BlobResult::Ok; }
    BlobResult commit() override { if(fail) return BlobResult::CommitFailed; bytes=pending; return BlobResult::Ok; }
};
struct Path {
    Memory memory; AccessSettingsStore store{memory}; AccessSettings live; AccessSetup setup{store,live}; LocalKeys keys;
    void press(Key key) {
        const auto identity=setup.view().identity;
        setup.accept(keys.accept({0,key,KeyEdge::Down}),identity);
        setup.accept(keys.accept({0,key,KeyEdge::Up}),identity);
    }
    void type(const char* text) {
        while(*text) { LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*text++; setup.accept(key,setup.view().identity); }
    }
    void desktop() { CHECK(setup.open(AccessGroup::Desktop,"")); type("sample-code"); press(Key::Enter); }
};
static void separate_source_fields_confirm_then_save_without_touching_linux() {
    Path p; SessionState session; const auto token=session.begin(); CHECK(session.transportConnected(token));
    CHECK(session.authenticated(token) && session.negotiated(token) && session.imagePresented(token));
    CHECK(p.setup.open(AccessGroup::Github,"SaMpLe-8089.app.github.dev"));
    CHECK(p.setup.view().identity.field==AccessField::CodespaceName); p.type("sample"); p.press(Key::Enter);
    CHECK(p.setup.view().identity.field==AccessField::GithubToken && p.setup.view().secret);
    p.type("sample-token"); const auto edit=p.setup.view().identity; p.press(Key::Enter);
    CHECK(p.setup.view().identity.page==AccessPage::Confirm && p.memory.writes==0 && !p.live.githubToken[0]);
    LocalKey enter{}; enter.event={0,Key::Enter,KeyEdge::Down}; p.setup.accept(enter,edit); CHECK(p.memory.writes==0);
    p.press(Key::Enter); CHECK(p.setup.outcome()==AccessOutcome::Saved && p.setup.changeGeneration()!=0);
    CHECK(std::strcmp(p.live.name,"sample")==0 && std::strcmp(p.live.githubToken,"sample-token")==0);
    CHECK(!p.live.serviceUser[0] && !p.live.desktopPin[0] && session.phase()==SessionPhase::Active);
    AccessSettings loaded; CHECK(p.store.load(loaded)==BlobResult::Ok && std::strcmp(loaded.githubToken,"sample-token")==0);
}
static void cancel_reset_and_lifecycle_guard_preserve_existing_values() {
    Path p; std::strcpy(p.live.desktopPin,"old-code");
    CHECK(!p.setup.open(AccessGroup::Github,"sample-8089.app.github.dev",true));
    CHECK(p.setup.open(AccessGroup::Desktop,"",true)); p.type("-edit"); p.press(Key::Option);
    CHECK(p.setup.outcome()==AccessOutcome::Cancelled && std::strcmp(p.live.desktopPin,"old-code")==0 && p.memory.writes==0);
    CHECK(p.setup.open(AccessGroup::Desktop,""));
    LocalKey lost{}; lost.event={0,Key::None,KeyEdge::Reset}; p.setup.accept(lost,p.setup.view().identity);
    CHECK(p.setup.outcome()==AccessOutcome::Cancelled && p.memory.writes==0);
}
static void source_name_identity_and_required_fields_reject_without_saving() {
    for(bool empty:{false,true}) {
        Path p; CHECK(p.setup.open(AccessGroup::Github,"different-8089.app.github.dev"));
        if(!empty) p.type("sample");
        p.press(Key::Enter);
        CHECK(p.setup.outcome()==(empty?AccessOutcome::Required:AccessOutcome::HostMismatch) && p.memory.writes==0);
    }
    Path p; CHECK(p.setup.open(AccessGroup::Service,"")); p.press(Key::Enter);
    CHECK(p.setup.view().identity.field==AccessField::ServicePassword); p.press(Key::Enter);
    CHECK(p.setup.outcome()==AccessOutcome::Required && !p.live.serviceUser[0] && p.memory.writes==0);
}
static void sensitive_view_is_readable_bounded_and_tab_cannot_hide_it() {
    Path p; CHECK(p.setup.open(AccessGroup::Github,"sample-8089.app.github.dev"));
    p.type("sample"); p.press(Key::Enter);
    for(unsigned i=0;i<300;++i) p.type("t");
    const auto hidden=p.setup.view(); CHECK(hidden.secret && hidden.revealed && std::strlen(hidden.value)==65);
    CHECK(std::all_of(hidden.value,hidden.value+65,[](auto c){return c=='t';}));
    p.press(Key::Tab); const auto visible=p.setup.view(); CHECK(visible.revealed && std::strlen(visible.value)==65);
    CHECK(std::all_of(visible.value,visible.value+65,[](auto c){return c=='t';}));
    p.press(Key::Tab); p.press(Key::Enter); const auto confirmation=p.setup.view();
    CHECK(confirmation.identity.page==AccessPage::Confirm && !confirmation.value[0]);
    p.press(Key::Enter); CHECK(std::strlen(p.live.githubToken)==255);
}
static void failed_save_or_changed_baseline_cannot_replace_live_configuration() {
    for(bool stale:{false,true}) {
        Path p; p.desktop(); if(stale) std::strcpy(p.live.serviceUser,"external-change"); else p.memory.fail=true;
        p.press(Key::Enter);
        CHECK(p.setup.outcome()==(stale?AccessOutcome::Stale:AccessOutcome::SaveFailed));
        CHECK(!p.live.desktopPin[0] && p.setup.changeGeneration()==0);
        if(stale) CHECK(p.memory.writes==0 && std::strcmp(p.live.serviceUser,"external-change")==0);
        else CHECK(p.setup.saveResult()==BlobResult::CommitFailed);
    }
}
static void unchanged_group_and_result_dismissal_do_not_write_or_undo_success() {
    Path p; std::strcpy(p.live.desktopPin,"old-code"); CHECK(p.store.save(p.live)==BlobResult::Ok); p.memory.writes=0;
    CHECK(p.setup.open(AccessGroup::Desktop,"")); p.press(Key::Enter);
    CHECK(p.setup.outcome()==AccessOutcome::Unchanged && p.memory.writes==0);
    p.press(Key::Option); CHECK(p.setup.open(AccessGroup::Desktop,"")); p.type("-new"); p.press(Key::Enter); p.press(Key::Enter);
    CHECK(p.setup.outcome()==AccessOutcome::Saved); const auto generation=p.setup.changeGeneration();
    p.press(Key::Option); CHECK(p.setup.outcome()==AccessOutcome::Saved && p.setup.changeGeneration()==generation);
    CHECK(std::strcmp(p.live.desktopPin,"old-code-new")==0);
}
static void a_buffered_editor_key_cannot_dismiss_an_unseen_result() {
    Path p;CHECK(p.setup.open(AccessGroup::Desktop,""));const auto editor=p.setup.view().identity;
    p.press(Key::Enter);CHECK(p.setup.outcome()==AccessOutcome::Required);
    const LocalKey down{{0,Key::Enter,KeyEdge::Down}};
    p.setup.accept(down,editor);CHECK(p.setup.view().identity.page==AccessPage::Result);
    p.setup.accept(down,p.setup.view().identity);CHECK(p.setup.view().identity.page==AccessPage::Closed);
    CHECK(p.memory.writes==0);
}
int main() {
    a_buffered_editor_key_cannot_dismiss_an_unseen_result();
    separate_source_fields_confirm_then_save_without_touching_linux();
    cancel_reset_and_lifecycle_guard_preserve_existing_values();
    source_name_identity_and_required_fields_reject_without_saving();
    sensitive_view_is_readable_bounded_and_tab_cannot_hide_it();
    failed_save_or_changed_baseline_cannot_replace_live_configuration();
    unchanged_group_and_result_dismissal_do_not_write_or_undo_success();
    std::puts("Access setup: 6 source-editor/confirmation/secret/persistence scenarios passed.");
}
