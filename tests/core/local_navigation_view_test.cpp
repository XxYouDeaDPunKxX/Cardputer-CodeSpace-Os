#include "csos/local_navigation_view.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static void press(LocalNavigation& nav,const MenuContext& context,Key key) {
    LocalKeys keys; nav.accept(keys.accept({0,key,KeyEdge::Down}),nav.snapshot(context),context);
}
static void snapshot_carries_both_model_and_navigation_identity() {
    LocalNavigation nav; MenuContext context{93,true}; nav.open(true);
    const auto expected=nav.snapshot(context); const auto view=menuView(nav,context);
    CHECK(view.identity.context.generation==93 && view.identity.page==MenuPage::Quick);
    CHECK(view.identity.navigation==expected.navigation && view.identity.navigation!=0);
    CHECK(view.rowCount==4 && view.total==5 && view.position==0 && view.rows[0].selected);
    CHECK(std::strcmp(view.rows[0].label,"Microphone")==0);
}
static void selected_window_follows_all_positions_with_bounded_strings() {
    LocalNavigation nav; MenuContext context{1,true}; nav.open(false);
    press(nav,context,Key::Tab); press(nav,context,Key::Enter); CHECK(nav.page()==MenuPage::Screens);
    for(unsigned i=0;i<nav.count();++i) {
        const auto view=menuView(nav,context); unsigned selected=0;
        CHECK(view.rowCount<=4 && view.total==nav.count() && view.position==i);
        for(unsigned j=0;j<view.rowCount;++j) {
            selected+=view.rows[j].selected?1:0;
            CHECK(std::memchr(view.rows[j].label,0,sizeof view.rows[j].label));
            CHECK(std::memchr(view.rows[j].detail,0,sizeof view.rows[j].detail));
            if(view.rows[j].selected) CHECK(std::strcmp(view.rows[j].label,nav.item(i,context).label)==0);
        }
        CHECK(selected==1); press(nav,context,Key::Tab);
    }
}
static void media_request_is_not_presented_as_proof_of_activity() {
    LocalNavigation nav; MenuContext context{1,true}; context.captureWanted=true;
    nav.open(true); const auto view=menuView(nav,context);
    CHECK(std::strcmp(view.rows[0].detail,"Requested")==0 && std::strcmp(view.rows[1].detail,"Off")==0);
    context.inSession=false; const auto offline=menuView(nav,context);
    CHECK(!offline.rows[0].enabled && offline.notice[0]);
}
static void confirmation_is_specific_and_closed_has_no_action_rows() {
    LocalNavigation nav; MenuContext context{1,true}; nav.open(true);
    for(unsigned i=0;i<4;++i) press(nav,context,Key::Tab);
    press(nav,context,Key::Enter); const auto view=menuView(nav,context);
    CHECK(view.identity.page==MenuPage::Confirm && view.rowCount==0 && view.position==0);
    CHECK(std::strstr(view.title,"Disconnect") && std::strstr(view.notice,"remain running"));
    nav.close(); const auto closed=menuView(nav,context);
    CHECK(closed.rowCount==0 && closed.total==0 && closed.title[0]==0);
}
static void starting_is_unavailable_during_linux_not_waiting_for_a_status_check() {
    LocalNavigation nav;MenuContext context{1,true,false,true};nav.open(true);
    for(unsigned i=0;i<3;++i)press(nav,context,Key::Tab);
    press(nav,context,Key::Enter);
    for(unsigned i=0;i<3;++i)press(nav,context,Key::Tab);
    press(nav,context,Key::Enter);press(nav,context,Key::Tab);
    const auto view=menuView(nav,context);
    CHECK(view.identity.page==MenuPage::Codespace && view.position==1);
    CHECK(std::strstr(view.notice,"during desktop") && !std::strstr(view.notice,"status"));
}
static void audio_errors_do_not_replace_the_controls_the_user_is_looking_for() {
    LocalNavigation nav;MenuContext context{1,true};nav.open(true);
    for(unsigned error=0;error<9;++error)for(bool healthy:{false,true})for(bool negotiated:{false,true}) {
        const auto base=menuView(nav,context);auto view=base;
        applyAudioMenuStatus(view,{healthy,negotiated,false,false,5,0,10,std::uint8_t(error)});
        for(unsigned n=0;n<view.rowCount;++n) {
            CHECK(std::strcmp(view.rows[n].label,base.rows[n].label)==0);
            CHECK(view.rows[n].action==base.rows[n].action && view.rows[n].enabled==base.rows[n].enabled);
        }
        if(error)CHECK(view.rows[0].detail[0]);
    }
}
static void recomposed_device_details_clear_bytes_from_previous_values() {
    MenuView reused;
    const LocalAction actions[]{LocalAction::TftBrightness,LocalAction::Quality,LocalAction::Fps,LocalAction::Cursor};
    for(unsigned i=0;i<4;++i) {
        reused.rows[i].action=actions[i];
        std::memset(reused.rows[i].detail,'X',sizeof reused.rows[i].detail);
    }
    DeviceMenuStatus status;
    status.frameReady=true;
    status.cursor=false;
    applyDeviceMenuStatus(reused,status);
    for(const auto& row:reused.rows) {
        const auto* end=static_cast<const char*>(std::memchr(row.detail,0,sizeof row.detail));
        CHECK(end);
        for(auto* p=end+1;p<row.detail+sizeof row.detail;++p)CHECK(*p==0);
    }
    reused.rows[0].action=LocalAction::BlankTft;
    status.externalDark=true;applyDeviceMenuStatus(reused,status);
    status.externalDark=false;applyDeviceMenuStatus(reused,status);
    CHECK(std::memcmp(reused.rows[0].detail,"On\0\0",4)==0);
    CHECK(std::memcmp(reused.rows[3].detail,"Off\0\0",5)==0);
}
int main() {
    recomposed_device_details_clear_bytes_from_previous_values();
    audio_errors_do_not_replace_the_controls_the_user_is_looking_for();
    snapshot_carries_both_model_and_navigation_identity();
    selected_window_follows_all_positions_with_bounded_strings();
    media_request_is_not_presented_as_proof_of_activity();
    confirmation_is_specific_and_closed_has_no_action_rows();
    starting_is_unavailable_during_linux_not_waiting_for_a_status_check();
    std::puts("PASS local menu view: bounded strings, identities, request states and canonical recomposition.");
}
