#include "csos/wifi_setup_view.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct UnusedStore : BlobPort {
    BlobResult read(std::uint8_t*,std::size_t,std::size_t& size) override { size=0; return BlobResult::Missing; }
    BlobResult write(const std::uint8_t*,std::size_t) override { CHECK(false); return BlobResult::Io; }
    BlobResult commit() override { CHECK(false); return BlobResult::Io; }
};
struct Fixture {
    UnusedStore port; WifiSettingsStore store{port}; WifiProfiles saved;
    WifiSetup setup{store,saved}; LocalKeys keys;
    void press(Key key) {
        setup.accept(keys.accept({0,key,KeyEdge::Down})); setup.accept(keys.accept({0,key,KeyEdge::Up}));
    }
    void open() { CHECK(setup.open()); CHECK(setup.scanned(setup.scanRequest(),nullptr,0,0,true)); }
};
static void scanning_and_network_rows_have_typed_english_copy() {
    Fixture f; CHECK(f.setup.open()); auto view=wifiSetupView(f.setup);
    CHECK(view.page==WifiSetupPage::Scanning && view.title==WifiText::Networks && view.rowCount==0);
    const WifiScanEntry scan[]={{"detected",-36,false}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),scan,1,20,true)); view=wifiSetupView(f.setup);
    CHECK(view.rowCount==3 && view.total==3 && view.position==0 && view.truncated);
    CHECK(std::strcmp(view.rows[0].label,"detected")==0 && view.rows[0].selected);
    CHECK(std::strcmp(view.rows[0].detail,"-36 dBm")==0);
    CHECK(std::strcmp(view.rows[1].label,wifiText(WifiText::Manual))==0);
    CHECK(std::strcmp(view.rows[2].label,wifiText(WifiText::ForgetAction))==0);
}
static void list_window_keeps_the_selected_item_visible_at_the_end() {
    Fixture f; WifiScanEntry scan[]={{"one",-30,false},{"two",-40,false},{"three",-50,false},{"four",-60,false}};
    CHECK(f.setup.open() && f.setup.scanned(f.setup.scanRequest(),scan,4,4,true));
    for(unsigned i=0;i<5;++i) f.press(Key::Tab);
    const auto view=wifiSetupView(f.setup);
    CHECK(view.rowCount==4 && view.position==5 && view.total==6);
    CHECK(view.rows[3].selected && std::strcmp(view.rows[3].label,wifiText(WifiText::ForgetAction))==0);
}
static void password_snapshot_stays_readable_after_tab() {
    Fixture f; f.open(); f.press(Key::Enter); f.press(Key::A); f.press(Key::Enter);
    f.press(Key::S); f.press(Key::E); f.press(Key::C); f.press(Key::R); f.press(Key::E); f.press(Key::T);
    const auto hidden=wifiSetupView(f.setup);
    CHECK(hidden.secret && hidden.revealed && hidden.title==WifiText::Password);
    CHECK(std::strcmp(hidden.value,"secret")==0 && std::strcmp(hidden.label,"a")==0);
    CHECK(std::strstr(hidden.value,"secret")!=nullptr);
    f.press(Key::Tab); const auto visible=wifiSetupView(f.setup);
    CHECK(visible.revealed && std::strcmp(visible.value,"secret")==0);
    CHECK(std::strcmp(hidden.value,"secret")==0); // owns its data, no editor pointer
    f.press(Key::Tab); CHECK(std::strcmp(wifiSetupView(f.setup).value,"secret")==0);
}
static void name_and_ready_views_do_not_claim_a_connected_network() {
    Fixture f; f.open(); f.press(Key::Enter);
    CHECK(wifiSetupView(f.setup).title==WifiText::Name);
    f.press(Key::A); const auto name=wifiSetupView(f.setup);
    CHECK(!name.secret && std::strcmp(name.value,"a")==0);
    f.press(Key::Enter); f.press(Key::Enter);
    const auto ready=wifiSetupView(f.setup);
    CHECK(ready.page==WifiSetupPage::CandidateReady && ready.title==WifiText::Prepared);
    CHECK(ready.value[0]==0 && std::strcmp(ready.label,"a")==0);
}
static void forget_views_use_selected_saved_name_without_password() {
    Fixture f; WifiProfile profile{}; std::strcpy(profile.ssid,"saved"); std::strcpy(profile.password,"private");
    CHECK(f.saved.remember(profile)); f.open(); f.press(Key::Tab); f.press(Key::Tab); f.press(Key::Enter);
    const auto list=wifiSetupView(f.setup);
    CHECK(list.title==WifiText::Forget && list.rowCount==1 && std::strcmp(list.rows[0].label,"saved")==0);
    f.press(Key::Enter); const auto confirm=wifiSetupView(f.setup);
    CHECK(confirm.title==WifiText::ConfirmForget && std::strcmp(confirm.label,"saved")==0 && confirm.value[0]==0);
}
static void failure_notices_and_catalog_do_not_become_commands() {
    Fixture f; CHECK(f.setup.open()); CHECK(f.setup.scanned(f.setup.scanRequest(),nullptr,0,0,false));
    CHECK(wifiSetupView(f.setup).notice==WifiText::ScanFailed);
    f.press(Key::Enter); f.press(Key::Enter);
    CHECK(wifiSetupView(f.setup).notice==WifiText::EmptyName);
    CHECK(std::strcmp(wifiText(WifiText::Networks),"Wi-Fi networks")==0);
    CHECK(std::strcmp(wifiText(WifiText::Manual),"Enter network name")==0);
    CHECK(wifiText(static_cast<WifiText>(255))[0]==0);
}
int main() {
    scanning_and_network_rows_have_typed_english_copy();
    list_window_keeps_the_selected_item_visible_at_the_end();
    password_snapshot_stays_readable_after_tab();
    name_and_ready_views_do_not_claim_a_connected_network();
    forget_views_use_selected_saved_name_without_password();
    failure_notices_and_catalog_do_not_become_commands();
    std::puts("Wi-Fi setup view: 6 bounded/plaintext snapshot scenarios passed.");
}
