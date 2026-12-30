#include "csos/wifi_setup.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Memory : BlobPort {
    std::vector<std::uint8_t> data, staged;
    unsigned writes=0;
    BlobResult writeResult=BlobResult::Ok, commitResult=BlobResult::Ok;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=data.size(); if(data.empty()) return BlobResult::Missing;
        if(size>capacity) return BlobResult::Corrupt;
        std::copy(data.begin(),data.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* bytes,std::size_t size) override {
        ++writes; if(writeResult!=BlobResult::Ok) return writeResult;
        staged.assign(bytes,bytes+size); return BlobResult::Ok;
    }
    BlobResult commit() override {
        if(commitResult!=BlobResult::Ok) return commitResult;
        data=staged; return BlobResult::Ok;
    }
};
static WifiProfile profile(const char* name,const char* password="sample-pass") {
    WifiProfile value{}; std::strncpy(value.ssid,name,sizeof value.ssid-1);
    std::strncpy(value.password,password,sizeof value.password-1); return value;
}
struct Fixture {
    Memory memory; WifiSettingsStore store{memory}; WifiProfiles saved;
    WifiSetup setup{store,saved}; LocalKeys keys;
    void press(Key key) {
        setup.accept(keys.accept({0,key,KeyEdge::Down}));
        setup.accept(keys.accept({0,key,KeyEdge::Up}));
    }
    void emptyScan() {
        CHECK(setup.open()); CHECK(setup.scanned(setup.scanRequest(),nullptr,0,0,true));
    }
    void select(unsigned item) {
        while(setup.selection()<item) press(Key::Tab);
        while(setup.selection()>item) press(Key::Semicolon);
        press(Key::Enter);
    }
};
static void scan_identity_deduplication_saved_access_and_truncation_are_explicit() {
    Fixture f; CHECK(f.saved.remember(profile("saved")));
    CHECK(f.setup.open()); const auto request=f.setup.scanRequest();
    CHECK(request!=0 && f.setup.page()==WifiSetupPage::Scanning && f.memory.writes==0);
    CHECK(f.setup.open() && f.setup.scanRequest()!=request);
    const WifiScanEntry records[]={{"visible",-35,false},{"visible",-60,true},{"",-20,false}};
    CHECK(!f.setup.scanned(request,records,3,12,true));
    CHECK(f.setup.scanned(f.setup.scanRequest(),records,3,12,true));
    CHECK(f.setup.page()==WifiSetupPage::Networks && f.setup.count()==2 && f.setup.truncated());
    CHECK(f.setup.choice(0)->detected && !f.setup.choice(0)->network.open);
    CHECK(f.setup.choice(1)->saved && !f.setup.choice(1)->detected);
    CHECK(f.setup.choice(2)==nullptr && f.setup.choice(99)==nullptr);
    CHECK(!f.setup.scanned(f.setup.scanRequest(),records,3,12,true));
    f.press(Key::R); CHECK(f.setup.page()==WifiSetupPage::Scanning && f.setup.scanRequest()!=request);
}
static void malformed_scans_fail_without_unbounded_names_or_false_ap_facts() {
    Fixture f; CHECK(f.saved.remember(profile("saved"))); CHECK(f.setup.open());
    WifiScanEntry bad{}; std::fill(std::begin(bad.ssid),std::end(bad.ssid),'x');
    CHECK(!f.setup.scanned(f.setup.scanRequest(),&bad,1,1,true));
    CHECK(f.setup.page()==WifiSetupPage::Scanning);
    CHECK(!f.setup.scanned(f.setup.scanRequest(),nullptr,1,1,true));
    CHECK(!f.setup.scanned(f.setup.scanRequest(),&bad,11,11,true));
    CHECK(f.setup.scanned(f.setup.scanRequest(),nullptr,0,0,false));
    CHECK(f.setup.page()==WifiSetupPage::Networks && f.setup.notice()==WifiSetupNotice::ScanFailed);
    CHECK(f.setup.count()==1 && f.setup.choice(0)->saved && !f.setup.choice(0)->detected);
}
static void manual_name_password_and_visibility_produce_only_a_candidate() {
    Fixture f; f.emptyScan(); f.select(0); // manual after zero networks
    CHECK(f.setup.page()==WifiSetupPage::Name);
    f.press(Key::Enter); CHECK(f.setup.notice()==WifiSetupNotice::EmptyName && f.setup.page()==WifiSetupPage::Name);
    f.press(Key::A); f.press(Key::Digit1); f.press(Key::Enter);
    CHECK(f.setup.page()==WifiSetupPage::Password && f.setup.editor().visible());
    f.press(Key::Case); f.press(Key::Digit2); f.press(Key::A);
    CHECK(std::strcmp(f.setup.editor().value(),"@A")==0);
    f.press(Key::Tab); CHECK(f.setup.editor().visible()); f.press(Key::Enter);
    CHECK(f.setup.page()==WifiSetupPage::CandidateReady && wifiProfileValid(f.setup.candidate()));
    CHECK(std::strcmp(f.setup.candidate().ssid,"a1")==0 && std::strcmp(f.setup.candidate().password,"@A")==0);
    CHECK(f.saved.count==0 && f.memory.writes==0);
}
static void saved_passwords_are_preloaded_and_observed_open_clears_credentials() {
    Fixture f; CHECK(f.saved.remember(profile("saved","old-pass"))); CHECK(f.setup.open());
    const WifiScanEntry secured[]={{"saved",-30,false}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),secured,1,1,true)); f.select(0);
    CHECK(f.setup.page()==WifiSetupPage::Password && std::strcmp(f.setup.editor().value(),"old-pass")==0);
    f.press(Key::Option); CHECK(f.setup.page()==WifiSetupPage::Networks && f.saved.count==1);
    CHECK(f.setup.open()); const WifiScanEntry open[]={{"saved",-30,true}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),open,1,1,true)); f.select(0);
    CHECK(f.setup.page()==WifiSetupPage::CandidateReady && f.setup.candidate().password[0]==0);
    CHECK(std::strcmp(f.saved.items[0].password,"old-pass")==0 && f.memory.writes==0);
}
static void unsaved_active_password_can_be_reused_and_cancel_does_not_modify_it() {
    Fixture f; const auto active=profile("active","session-pass"); CHECK(f.setup.open(active));
    const WifiScanEntry entries[]={{"active",-40,false}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),entries,1,1,true)); f.select(0);
    CHECK(std::strcmp(f.setup.editor().value(),"session-pass")==0);
    f.press(Key::Backspace); f.press(Key::Option);
    CHECK(f.setup.page()==WifiSetupPage::Networks && f.memory.writes==0 && f.saved.count==0);
    CHECK(std::strcmp(active.password,"session-pass")==0);
    f.press(Key::Option); CHECK(f.setup.page()==WifiSetupPage::Closed);
}
static void a_ninth_profile_is_refused_before_changing_network_or_storage() {
    Fixture f;
    for(unsigned i=0;i<8;++i) CHECK(f.saved.remember(profile((std::string("saved")+std::to_string(i)).c_str())));
    CHECK(f.setup.open()); const WifiScanEntry records[]={{"new",-30,true}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),records,1,1,true)); f.select(0);
    CHECK(f.setup.page()==WifiSetupPage::Networks && f.setup.notice()==WifiSetupNotice::ProfilesFull);
    CHECK(f.saved.count==8 && f.memory.writes==0);
}
static void forget_is_confirmed_saved_by_identity_and_reports_active_removal() {
    Fixture f; const auto active=profile("active");
    CHECK(f.saved.remember(profile("other")) && f.saved.remember(active));
    CHECK(f.store.save(f.saved)==BlobResult::Ok); f.memory.writes=0;
    CHECK(f.setup.open(active)); CHECK(f.setup.scanned(f.setup.scanRequest(),nullptr,0,0,true));
    f.select(f.setup.count()+1); CHECK(f.setup.page()==WifiSetupPage::Forget);
    f.select(1); CHECK(f.setup.page()==WifiSetupPage::ConfirmForget && f.memory.writes==0);
    f.press(Key::Grave); CHECK(f.setup.page()==WifiSetupPage::Forget && f.saved.count==2);
    f.press(Key::Enter); CHECK(f.setup.page()==WifiSetupPage::ConfirmForget);
    // Saved order changes before confirmation; deletion must still target active.
    std::swap(f.saved.items[0],f.saved.items[1]); f.saved.preferred=0;
    f.press(Key::Enter);
    CHECK(f.setup.page()==WifiSetupPage::Networks && f.saved.count==1 && f.saved.find("active")==-1);
    CHECK(f.saved.find("other")==0 && f.setup.forgottenActive() && f.memory.writes==1);
}
static void failed_forget_commit_preserves_runtime_and_durable_records() {
    Fixture f; CHECK(f.saved.remember(profile("keep"))); CHECK(f.store.save(f.saved)==BlobResult::Ok);
    const auto bytes=f.memory.data; f.memory.commitResult=BlobResult::CommitFailed;
    f.emptyScan(); f.select(f.setup.count()+1); f.press(Key::Enter);
    CHECK(f.setup.page()==WifiSetupPage::ConfirmForget); f.press(Key::Enter);
    CHECK(f.setup.page()==WifiSetupPage::Forget && f.setup.notice()==WifiSetupNotice::SaveFailed);
    CHECK(f.setup.saveResult()==BlobResult::CommitFailed && f.saved.find("keep")==0 && f.memory.data==bytes);
}
static void lost_input_and_closed_pages_reject_late_scan_and_edit_results() {
    Fixture f; CHECK(f.setup.open()); const auto request=f.setup.scanRequest();
    f.setup.accept(f.keys.accept({0,Key::None,KeyEdge::Reset}));
    CHECK(f.setup.page()==WifiSetupPage::Closed);
    CHECK(!f.setup.scanned(request,nullptr,0,0,true));
    f.emptyScan(); f.select(0); f.press(Key::A);
    f.setup.accept(f.keys.accept({0,Key::None,KeyEdge::Reset}));
    f.press(Key::Enter); CHECK(f.setup.page()==WifiSetupPage::Closed && f.memory.writes==0);
}
static void invalid_saved_or_active_input_cannot_open_setup() {
    Fixture f; f.saved.count=9; CHECK(!f.setup.open() && f.setup.page()==WifiSetupPage::Closed);
    f.saved={}; auto invalid=profile("bad"); std::fill(std::begin(invalid.password),std::end(invalid.password),'x');
    CHECK(!f.setup.open(invalid) && f.setup.page()==WifiSetupPage::Closed);
    f.emptyScan(); f.select(1);
    CHECK(f.setup.notice()==WifiSetupNotice::NoSavedNetworks && f.setup.page()==WifiSetupPage::Networks);
}
static void full_scan_and_saved_windows_keep_manual_and_forget_reachable() {
    Fixture f; WifiScanEntry scan[WifiSetup::ScanCapacity]{};
    for(unsigned i=0;i<WifiProfiles::Capacity;++i)
        CHECK(f.saved.remember(profile((std::string("saved-")+std::to_string(i)).c_str())));
    for(unsigned i=0;i<WifiSetup::ScanCapacity;++i) {
        const auto name=std::string("found-")+std::to_string(i);
        std::strcpy(scan[i].ssid,name.c_str()); scan[i].rssi=-static_cast<std::int16_t>(i+30);
    }
    CHECK(f.setup.open() && f.setup.scanned(f.setup.scanRequest(),scan,WifiSetup::ScanCapacity,50,true));
    CHECK(f.setup.count()==WifiSetup::ChoiceCapacity && f.setup.truncated());
    CHECK(f.setup.choice(WifiSetup::ChoiceCapacity-1)->saved && f.setup.choice(WifiSetup::ChoiceCapacity)==nullptr);
    f.select(f.setup.count()); CHECK(f.setup.page()==WifiSetupPage::Name);
    f.press(Key::Option); CHECK(f.setup.page()==WifiSetupPage::Networks);
    f.select(f.setup.count()+1); CHECK(f.setup.page()==WifiSetupPage::Forget);
    CHECK(f.memory.writes==0);
}
static void forgotten_active_network_cannot_recover_password_from_the_same_picker() {
    Fixture f;const auto active=profile("active","forgotten-secret");
    CHECK(f.saved.remember(active) && f.store.save(f.saved)==BlobResult::Ok && f.setup.open(active));
    const WifiScanEntry found[]={{"active",-40,false}};
    CHECK(f.setup.scanned(f.setup.scanRequest(),found,1,1,true));
    f.select(0);CHECK(std::strcmp(f.setup.editor().value(),"forgotten-secret")==0);
    f.press(Key::Option);f.select(f.setup.count()+1);
    CHECK(f.setup.page()==WifiSetupPage::Forget);f.press(Key::Enter);f.press(Key::Enter);
    CHECK(f.saved.find("active")<0 && f.setup.forgottenActive());
    f.select(0);CHECK(f.setup.page()==WifiSetupPage::Password && !f.setup.editor().value()[0]);
}
int main() {
    scan_identity_deduplication_saved_access_and_truncation_are_explicit();
    malformed_scans_fail_without_unbounded_names_or_false_ap_facts();
    manual_name_password_and_visibility_produce_only_a_candidate();
    saved_passwords_are_preloaded_and_observed_open_clears_credentials();
    unsaved_active_password_can_be_reused_and_cancel_does_not_modify_it();
    a_ninth_profile_is_refused_before_changing_network_or_storage();
    forget_is_confirmed_saved_by_identity_and_reports_active_removal();
    failed_forget_commit_preserves_runtime_and_durable_records();
    lost_input_and_closed_pages_reject_late_scan_and_edit_results();
    invalid_saved_or_active_input_cannot_open_setup();
    full_scan_and_saved_windows_keep_manual_and_forget_reachable();
    forgotten_active_network_cannot_recover_password_from_the_same_picker();
    std::puts("Wi-Fi setup: 12 selection/edit/confirmed-forget scenarios passed.");
}
