#include "csos/wifi_station.hpp"
#include "csos/wifi_setup.hpp"
#include "csos/wifi_setup_scan.hpp"
#include "csos/network_runtime.hpp"
#include "csos/session_network_setup.hpp"
#include "csos/access_setup.hpp"
#include "csos/local_application.hpp"
#include "fake_idf.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <utility>
#include <vector>

#define CHECK(expression) do { if (!(expression)) { \
    std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expression); std::exit(1); } } while (false)
using namespace csos;
const char* WIFI_EVENT = "wifi";
const char* IP_EVENT = "ip";
static int lockDepth;
static std::function<void()> afterQueryUnlock;
static bool queryCompletedForUnlock;
void fakeEnter() { ++lockDepth; }
void fakeExit() {
    CHECK(lockDepth>0); --lockDepth;
    if(lockDepth==0 && afterQueryUnlock && queryCompletedForUnlock) {
        queryCompletedForUnlock=false;
        auto action=std::exchange(afterQueryUnlock,{}); action();
    }
}
static void io() { CHECK(lockDepth==0); }
static esp_netif_t netif;
static esp_event_handler_t wifiCallback, ipCallback;
static void* callbackOwner;
static bool associated, up;
static esp_netif_ip_info_t currentIp;
static wifi_ap_record_t ap;
static wifi_config_t configuration;
static unsigned starts, stops, connects, deinitializations, destroys;
static unsigned netifInitializations, loopCreations;
static esp_err_t initResult=ESP_OK, connectResult=ESP_OK, startResult=ESP_OK;
static std::function<void()> duringIpRead;
static std::function<void()> afterIpRead;
esp_err_t esp_netif_init() { io(); ++netifInitializations; return ESP_OK; }
esp_err_t esp_event_loop_create_default() { io(); ++loopCreations; return ESP_OK; }
esp_netif_t* esp_netif_new(const esp_netif_config_t*) { io(); return &netif; }
esp_err_t esp_netif_attach_wifi_station(esp_netif_t*) { io(); return ESP_OK; }
esp_err_t esp_wifi_set_default_wifi_sta_handlers() { io(); return ESP_OK; }
esp_err_t esp_wifi_init(const wifi_init_config_t* config) { io(); CHECK(config->nvs_enable==0); return initResult; }
esp_err_t esp_wifi_set_storage(int storage) { io(); CHECK(storage==WIFI_STORAGE_RAM); return ESP_OK; }
esp_err_t esp_wifi_set_mode(int mode) { io(); CHECK(mode==WIFI_MODE_STA); return ESP_OK; }
esp_err_t esp_wifi_set_ps(int mode) { io(); CHECK(mode==WIFI_PS_NONE); return ESP_OK; }
esp_err_t esp_event_handler_instance_register(esp_event_base_t base,int,esp_event_handler_t callback,void* owner,esp_event_handler_instance_t* out) {
    io(); callbackOwner=owner;
    if(base==WIFI_EVENT) wifiCallback=callback; else ipCallback=callback;
    *out=owner; return ESP_OK;
}
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t base,int,esp_event_handler_instance_t) {
    io(); if(base==WIFI_EVENT) wifiCallback=nullptr; else ipCallback=nullptr; return ESP_OK;
}
esp_err_t esp_wifi_deinit() { io(); ++deinitializations; return ESP_OK; }
esp_err_t esp_wifi_clear_default_wifi_driver_and_handlers(esp_netif_t*) { io(); return ESP_OK; }
void esp_netif_destroy(esp_netif_t*) { io(); ++destroys; }
esp_err_t esp_wifi_stop() { io(); ++stops; return ESP_OK; }
esp_err_t esp_wifi_start() { io(); ++starts; return startResult; }
esp_err_t esp_wifi_connect() { io(); ++connects; return connectResult; }
esp_err_t esp_wifi_set_config(int,const wifi_config_t* config) { io(); configuration=*config; return ESP_OK; }
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t* out) { io(); *out=ap; return associated?ESP_OK:ESP_ERR_WIFI_NOT_CONNECT; }
esp_err_t esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t* out) {
    io(); if(duringIpRead) { auto action=std::exchange(duringIpRead,{}); action(); }
    *out=currentIp;
    if(afterIpRead) { auto action=std::exchange(afterIpRead,{}); action(); }
    if(afterQueryUnlock) queryCompletedForUnlock=true;
    return ESP_OK;
}
bool esp_netif_is_netif_up(esp_netif_t*) { io(); return up; }
const char* esp_err_to_name(esp_err_t) { return "simulated error"; }

// Deterministic scheduling of actual production worker code; only SDK I/O is
// replaced. Hooks exercise cancellation while the blocking API owns the list.
static TaskFunction_t scanTask;
static void* scanOwner;
static bool taskCreationFails;
static unsigned scanStarts, scanStops, listReads, listClears;
static bool scanExecuting;
static bool scanListHeld;
static std::size_t scanRecordAt;
static std::vector<wifi_ap_record_t> scanRecords;
static esp_err_t scanError, numberError, recordsError, clearError;
static esp_err_t scanStopError;
static std::function<void()> duringScan;
static std::function<void()> duringRecord;
BaseType_t xTaskCreate(TaskFunction_t task,const char*,std::uint32_t,void* owner,unsigned,TaskHandle_t*) {
    io(); CHECK(!scanTask);
    if(taskCreationFails) return 0;
    scanTask=task; scanOwner=owner; return pdPASS;
}
void vTaskDelete(TaskHandle_t task) { io(); CHECK(task==nullptr); }
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*,bool block) {
    io(); CHECK(block && !scanExecuting && !scanListHeld); scanExecuting=true; ++scanStarts;
    scanRecordAt=0; scanListHeld=!scanRecords.empty();
    if(duringScan) { auto action=std::exchange(duringScan,{}); action(); }
    scanExecuting=false; return scanError;
}
esp_err_t esp_wifi_scan_stop() { io(); ++scanStops; return scanStopError; }
esp_err_t esp_wifi_scan_get_ap_num(std::uint16_t* out) {
    io(); CHECK(!scanExecuting); *out=static_cast<std::uint16_t>(scanRecords.size()); return numberError;
}
esp_err_t esp_wifi_scan_get_ap_records(std::uint16_t* count,wifi_ap_record_t* out) {
    io(); CHECK(!scanExecuting); ++listReads;
    *count=std::min(*count,static_cast<std::uint16_t>(scanRecords.size()));
    std::copy_n(scanRecords.begin(),*count,out);
    if(recordsError==ESP_OK) scanListHeld=false;
    return recordsError;
}
esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t* out) {
    io(); CHECK(!scanExecuting); ++listReads;
    if(recordsError!=ESP_OK) return recordsError;
    if(scanRecordAt>=scanRecords.size()) return ESP_FAIL;
    *out=scanRecords[scanRecordAt++];
    if(duringRecord) { auto action=std::exchange(duringRecord,{}); action(); }
    if(scanRecordAt==scanRecords.size()) scanListHeld=false;
    return ESP_OK;
}
esp_err_t esp_wifi_clear_ap_list() {
    io(); CHECK(!scanExecuting); ++listClears;
    if(clearError==ESP_OK) scanListHeld=false;
    return clearError;
}
static void runScanTask() {
    CHECK(scanTask); auto task=std::exchange(scanTask,nullptr); task(scanOwner);
}
static wifi_ap_record_t scanRecord(const char* name,int signal,int auth=WIFI_AUTH_WPA2_PSK) {
    wifi_ap_record_t out{}; std::strncpy(reinterpret_cast<char*>(out.ssid),name,32);
    out.rssi=static_cast<std::int8_t>(signal); out.authmode=auth; return out;
}

static void wifiEvent(int id, void* data=nullptr) { CHECK(wifiCallback); wifiCallback(callbackOwner,WIFI_EVENT,id,data); }
static void gotIp(std::uint32_t address, esp_netif_t* which=&netif) {
    CHECK(ipCallback); ip_event_got_ip_t event{which,{}}; event.ip_info.ip.addr=address;
    ipCallback(callbackOwner,IP_EVENT,IP_EVENT_STA_GOT_IP,&event);
}
static WifiProfile target() {
    WifiProfile value{}; std::strcpy(value.ssid,"test-network"); std::strcpy(value.password,"sample-pass"); return value;
}
static void resetStation(std::uint32_t attempt) {
    CHECK(wifiStation().stop(attempt));
    wifiEvent(WIFI_EVENT_STA_STOP);
    associated=up=false; currentIp={}; ap={};
    CHECK(wifiStationObservation().phase==StationPhase::Stopped);
}
static void startStation(std::uint32_t attempt) {
    CHECK(wifiStation().start(target(),attempt));
    CHECK(wifiStationObservation().phase==StationPhase::Starting);
    wifiEvent(WIFI_EVENT_STA_START);
    CHECK(wifiStationObservation().phase==StationPhase::Starting);
}
static void physicalIp(std::uint32_t address) {
    associated=up=true; currentIp.ip.addr=address;
    std::strcpy(reinterpret_cast<char*>(ap.ssid),"test-network"); gotIp(address);
}
static void checked_initialization_and_no_implicit_radio_start() {
    CHECK(!wifiStation().start(target(),1));
    initResult=ESP_ERR_NO_MEM; CHECK(!initializeWifiStation() && destroys==1);
    initResult=ESP_OK; CHECK(initializeWifiStation() && initializeWifiStation());
    CHECK(netifInitializations==1 && loopCreations==1);
    CHECK(starts==0 && connects==0 && deinitializations==0);
    CHECK(wifiStationObservation().phase==StationPhase::Stopped);
}
static void intent_and_ip_event_are_not_verified_connectivity() {
    startStation(1);
    CHECK(connects==1); gotIp(1);
    CHECK(wifiStationObservation().phase==StationPhase::Starting);
    physicalIp(1);
    esp_netif_t other; gotIp(2,&other);
    ap.primary=11;
    const auto online=wifiStationObservation();
    CHECK(online.phase==StationPhase::Online && online.attempt==1 && online.link!=0);
    CHECK(online.rssi==ap.rssi);
    CHECK(online.channel==11 && online.address==1);
    CHECK(std::strcmp(online.ssid,"test-network")==0);
    // Association loss is found even before a disconnect event is delivered.
    associated=false;
    const auto offline=wifiStationObservation();
    CHECK(offline.phase==StationPhase::Failed && offline.channel==0 && offline.address==0);
}
static void stopped_barrier_and_deferred_connect() {
    resetStation(2);
    CHECK(wifiStation().start(target(),3)); const auto before=connects;
    wifiEvent(WIFI_EVENT_STA_START); CHECK(connects==before);
    wifiStationObservation(); CHECK(connects==before+1);
    CHECK(wifiStation().stop(4));
    CHECK(!wifiStation().start(target(),5));
    wifiEvent(WIFI_EVENT_STA_START); wifiStationObservation(); CHECK(connects==before+1);
    wifiEvent(WIFI_EVENT_STA_STOP); CHECK(wifiStation().start(target(),5));
    wifiEvent(WIFI_EVENT_STA_START); wifiStationObservation();
    physicalIp(2); CHECK(wifiStationObservation().phase==StationPhase::Online);
}
static void native_arrays_accept_full_boundaries() {
    resetStation(6); auto value=target();
    std::fill(std::begin(value.ssid),std::end(value.ssid)-1,'s');
    std::fill(std::begin(value.password),std::end(value.password)-1,'a');
    CHECK(wifiStation().start(value,7));
    CHECK(std::all_of(std::begin(configuration.sta.ssid),std::end(configuration.sta.ssid),[](auto b){return b=='s';}));
    CHECK(std::all_of(std::begin(configuration.sta.password),std::end(configuration.sta.password),[](auto b){return b=='a';}));
}
static void connect_failure_is_observable() {
    resetStation(8); connectResult=ESP_ERR_INVALID_STATE;
    CHECK(wifiStation().start(target(),9)); wifiEvent(WIFI_EVENT_STA_START);
    CHECK(wifiStationObservation().phase==StationPhase::Failed);
    CHECK(wifiStationDiagnostic().operation==WifiStationOperation::Connect);
    connectResult=ESP_OK;
}
static void delayed_ip_hints_do_not_discard_current_verified_connectivity() {
    resetStation(16); startStation(17); physicalIp(20);
    const auto ready=wifiStationObservation(); CHECK(ready.phase==StationPhase::Online);
    gotIp(19); // delayed event; the actual interface still owns address 20
    const auto after=wifiStationObservation();
    CHECK(after.phase==StationPhase::Online && after.link==ready.link);
    CHECK(wifiStationObservation().phase==StationPhase::Online);
    duringIpRead=[] { gotIp(21); }; // newer hint races a query that still sees 20
    CHECK(wifiStationObservation().phase==StationPhase::Starting);
    const auto stable=wifiStationObservation();
    CHECK(stable.phase==StationPhase::Online && stable.link==ready.link);
    ip_event_got_ip_t lost{&netif,{}};
    ipCallback(callbackOwner,IP_EVENT,IP_EVENT_STA_LOST_IP,&lost);
    CHECK(wifiStationObservation().phase==StationPhase::Online);
    afterIpRead=[] {
        currentIp.ip.addr=0; ip_event_got_ip_t lostDuringQuery{&netif,{}};
        ipCallback(callbackOwner,IP_EVENT,IP_EVENT_STA_LOST_IP,&lostDuringQuery);
    };
    CHECK(wifiStationObservation().phase!=StationPhase::Online);
    const auto unavailable=wifiStationObservation();
    CHECK(unavailable.phase==StationPhase::Failed && unavailable.link!=ready.link);
}
static void ip_change_during_verification_cannot_publish_stale_online() {
    resetStation(10); startStation(11); physicalIp(3);
    const auto first=wifiStationObservation(); CHECK(first.phase==StationPhase::Online);
    duringIpRead=[] { physicalIp(4); };
    const auto changing=wifiStationObservation();
    // The current AP/IP query has already observed address 4. Publishing that
    // freshly verified link is valid; returning Online with the OLD link is not.
    CHECK(changing.phase==StationPhase::Online && changing.link!=first.link);
    const auto next=wifiStationObservation(); CHECK(next.phase==StationPhase::Online && next.link==changing.link);
}
static void a_hint_between_verification_and_publication_cannot_escape_as_old_online() {
    for(bool lost : {false,true}) {
        resetStation(18); startStation(19); physicalIp(30);
        const auto ready=wifiStationObservation(); CHECK(ready.phase==StationPhase::Online);
        afterQueryUnlock=[lost] {
            if(!lost) physicalIp(31);
            else {
                currentIp.ip.addr=0; ip_event_got_ip_t event{&netif,{}};
                ipCallback(callbackOwner,IP_EVENT,IP_EVENT_STA_LOST_IP,&event);
            }
        };
        const auto racing=wifiStationObservation();
        if(racing.phase!=StationPhase::Online)CHECK(racing.channel==0 && racing.address==0);
        CHECK(racing.phase!=StationPhase::Online || racing.link!=ready.link);
        const auto current=wifiStationObservation();
        CHECK(current.phase==(lost?StationPhase::Failed:StationPhase::Online));
        CHECK(current.link!=ready.link);
        CHECK(current.address==(lost?0u:31u));
    }
}
static void repeated_stop_reuses_the_pending_barrier() {
    const auto before=stops;
    CHECK(wifiStation().stop(12) && wifiStation().stop(13));
    CHECK(stops==before+1);
    wifiEvent(WIFI_EVENT_STA_STOP);
    const auto stopped=wifiStationObservation(); CHECK(stopped.phase==StationPhase::Stopped && stopped.attempt==13);
}
struct ProfileMemory : BlobPort {
    std::vector<std::uint8_t> durable, pending;
    unsigned writes=0;
    BlobResult read(std::uint8_t* out,std::size_t capacity,std::size_t& size) override {
        size=durable.size();
        if(durable.empty()) return BlobResult::Missing;
        if(size>capacity) return BlobResult::Corrupt;
        std::copy(durable.begin(),durable.end(),out); return BlobResult::Ok;
    }
    BlobResult write(const std::uint8_t* data,std::size_t size) override {
        ++writes; pending.assign(data,data+size); return BlobResult::Ok;
    }
    BlobResult commit() override { durable=pending; return BlobResult::Ok; }
};
static void real_adapter_transaction_home_and_store_work_together() {
    for(bool cancel : {true,false}) {
        resetStation(14);
        ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved;
        auto previous=target(); std::strcpy(previous.ssid,"previous-network");
        CHECK(saved.remember(previous) && store.save(saved)==BlobResult::Ok); memory.writes=0;
        HomeState home; home.network(true);
        NetworkChange change(wifiStation(),store,saved,home);
        CHECK(change.begin(target(),previous,1) && !home.online());
        change.observe(wifiStationObservation(),2); // stopped -> start candidate
        wifiEvent(WIFI_EVENT_STA_START); change.observe(wifiStationObservation(),3);
        physicalIp(10);
        if(cancel) change.cancel();
        change.observe(wifiStationObservation(),4);
        if(cancel) {
            CHECK(!home.online() && memory.writes==0);
            wifiEvent(WIFI_EVENT_STA_STOP); change.observe(wifiStationObservation(),5);
            wifiEvent(WIFI_EVENT_STA_START); change.observe(wifiStationObservation(),6);
            associated=up=true; currentIp.ip.addr=11;
            std::strcpy(reinterpret_cast<char*>(ap.ssid),previous.ssid); gotIp(11);
            change.observe(wifiStationObservation(),7);
            CHECK(home.online() && change.outcome()==NetworkChangeOutcome::Cancelled && memory.writes==0);
            CHECK(saved.count==1 && saved.find("test-network")==-1);
        } else {
            CHECK(home.online() && change.outcome()==NetworkChangeOutcome::Connected && memory.writes==1);
            CHECK(change.saveState()==NetworkSaveState::Saved && saved.find("test-network")==1 && saved.preferred==1);
            CHECK(!home.canConnect(4)); // Wi-Fi completion is not desktop readiness.
        }
    }
}
static void scan_only_radio_never_connects_and_bounded_results_reach_picker() {
    resetStation(40); const auto connectedBefore=connects;
    CHECK(!wifiScan().start(0,0)); CHECK(wifiScan().start(100,1));
    CHECK(!wifiScan().start(101,2) && !scanTask);
    wifiEvent(WIFI_EVENT_STA_START);
    CHECK(wifiScan().observe(3).phase==WifiScanPhase::Pending && scanTask);
    wifiStationObservation(); CHECK(connects==connectedBefore);
    CHECK(wifiStationObservation().phase!=StationPhase::Online);
    scanRecords.clear();
    scanRecords.push_back(scanRecord("test-network",-20));
    scanRecords.push_back(scanRecord("test-network",-25));
    scanRecords.push_back(scanRecord("open-network",-30,WIFI_AUTH_OPEN));
    for(unsigned i=3;i<13;++i) scanRecords.push_back(scanRecord("another-network",-40));
    runScanTask();
    const auto result=wifiScan().observe(4);
    CHECK(result.request==100 && result.phase==WifiScanPhase::Ready && result.count==10 && result.total==13);
    CHECK(result.entries[0].rssi==-20 && !result.entries[0].open && result.entries[2].open);
    CHECK(!scanListHeld);
    ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved;
    WifiSetup setup(store,saved); CHECK(setup.open());
    CHECK(setup.scanned(setup.scanRequest(),result.entries,result.count,result.total,true));
    CHECK(setup.truncated() && setup.count()==3 && setup.choice(0)->network.rssi==-20);
    CHECK(memory.writes==0 && connects==connectedBefore);
}
static void online_scan_preserves_link_and_empty_scan_is_successful() {
    resetStation(41); startStation(42); physicalIp(50);
    const auto online=wifiStationObservation(); const auto before=stops;
    CHECK(wifiScan().start(102,5)); CHECK(scanTask);
    scanRecords.clear(); runScanTask();
    const auto empty=wifiScan().observe(6);
    CHECK(empty.phase==WifiScanPhase::Ready && empty.count==0 && empty.total==0);
    const auto after=wifiStationObservation();
    CHECK(after.phase==StationPhase::Online && after.link==online.link && stops==before);
}
static void cancelled_worker_cannot_publish_or_be_overtaken() {
    CHECK(wifiScan().start(103,7)); wifiScan().cancel(999);
    CHECK(wifiScan().observe(8).phase==WifiScanPhase::Pending);
    wifiScan().cancel(103);
    CHECK(!wifiScan().start(104,9));
    const auto before=scanStarts; runScanTask();
    CHECK(scanStarts==before && wifiScan().observe(10).phase==WifiScanPhase::Cancelled);
    CHECK(wifiScan().start(104,11));
    duringScan=[] {
        wifiScan().cancel(104); wifiScan().observe(12);
        CHECK(!wifiScan().start(105,13));
    };
    const auto cleared=listClears; runScanTask();
    const auto cancelled=wifiScan().observe(14);
    CHECK(cancelled.request==104 && cancelled.phase==WifiScanPhase::Cancelled && cancelled.count==0);
    CHECK(listClears==cleared+1 && scanStops>0);
}
static void scan_timeout_wrap_and_stop_wait_for_cleanup() {
    const auto stopBefore=stops;
    CHECK(wifiScan().start(105,0xfffffff0u));
    duringScan=[] {
        CHECK(wifiScan().observe(0x2ed0u).phase==WifiScanPhase::Pending); // +12000
        CHECK(wifiStation().stop(43));
        CHECK(!wifiStation().start(target(),44));
    };
    runScanTask();
    CHECK(stops==stopBefore);
    const auto timedOut=wifiScan().observe(0x2ed1u);
    CHECK(timedOut.phase==WifiScanPhase::Failed && timedOut.error==ESP_ERR_TIMEOUT && timedOut.count==0);
    wifiStationObservation(); CHECK(stops==stopBefore+1);
    CHECK(wifiStationObservation().phase!=StationPhase::Stopped);
    wifiEvent(WIFI_EVENT_STA_STOP); CHECK(wifiStationObservation().phase==StationPhase::Stopped);
}
static void scan_failures_are_visible_and_driver_lists_are_freed() {
    // A failed task allocation does not leave the owner busy.
    taskCreationFails=true; CHECK(wifiScan().start(106,20)); wifiEvent(WIFI_EVENT_STA_START);
    CHECK(wifiScan().observe(21).phase==WifiScanPhase::Failed && !scanTask);
    taskCreationFails=false;
    for(unsigned stage=0;stage<3;++stage) {
        scanError=stage==0?ESP_ERR_INVALID_STATE:ESP_OK;
        numberError=stage==1?ESP_ERR_INVALID_STATE:ESP_OK;
        recordsError=stage==2?ESP_ERR_NO_MEM:ESP_OK;
        CHECK(wifiScan().start(107+stage,22)); const auto before=listClears;
        runScanTask(); const auto failed=wifiScan().observe(23);
        CHECK(failed.phase==WifiScanPhase::Failed && failed.count==0 && failed.error!=ESP_OK);
        CHECK(listClears==before+1);
    }
    scanError=numberError=recordsError=ESP_OK;
    scanRecords={scanRecord("12345678901234567890123456789012",-55)};
    CHECK(wifiScan().start(110,24)); runScanTask();
    const auto full=wifiScan().observe(25);
    CHECK(full.phase==WifiScanPhase::Ready && std::strlen(full.entries[0].ssid)==32);
    CHECK(std::strcmp(full.entries[0].ssid,"12345678901234567890123456789012")==0);
    // Cleanup failure quarantines the scan owner instead of leaking silently
    // and starting another scan over the unowned driver list.
    recordsError=ESP_ERR_NO_MEM; clearError=ESP_ERR_INVALID_STATE;
    CHECK(wifiScan().start(111,26)); runScanTask();
    const auto broken=wifiScan().observe(27);
    CHECK(broken.phase==WifiScanPhase::Failed && broken.cleanupError==ESP_ERR_INVALID_STATE);
    CHECK(wifiScan().start(112,28));
    CHECK(wifiScan().observe(29).phase==WifiScanPhase::Failed && !scanTask);
}
static void failed_scan_stop_remains_diagnostic_after_worker_finishes() {
    CHECK(wifiScan().start(115,40));
    duringScan=[] {
        scanStopError=ESP_ERR_INVALID_STATE; wifiScan().cancel(115); wifiScan().observe(41);
    };
    runScanTask(); const auto cancelled=wifiScan().observe(42);
    CHECK(cancelled.phase==WifiScanPhase::Cancelled && cancelled.count==0);
    CHECK(cancelled.error==ESP_ERR_INVALID_STATE);
    scanStopError=ESP_OK;
}
static void failed_scan_radio_start_allows_clean_retry() {
    resetStation(46); startResult=ESP_ERR_NO_MEM;
    CHECK(wifiScan().start(116,43));
    const auto failed=wifiScan().observe(44);
    CHECK(failed.phase==WifiScanPhase::Failed && failed.error==ESP_ERR_NO_MEM && !scanTask);
    CHECK(wifiStationObservation().phase==StationPhase::Stopped);
    startResult=ESP_OK; CHECK(wifiScan().start(117,45));
    wifiEvent(WIFI_EVENT_STA_START); wifiScan().observe(46); runScanTask();
    CHECK(wifiScan().observe(47).phase==WifiScanPhase::Ready);
}
static void real_scan_binding_routes_keyboard_to_the_detected_network() {
    resetStation(45);
    ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved;
    WifiSetup setup(store,saved); WifiSetupScan binding(setup,wifiScan()); LocalKeys keys;
    CHECK(setup.open()); binding.tick(30);
    CHECK(setup.page()==WifiSetupPage::Scanning && !scanTask);
    wifiEvent(WIFI_EVENT_STA_START); binding.tick(31); CHECK(scanTask);
    scanRecords={scanRecord("picked-network",-42)}; runScanTask(); binding.tick(32);
    CHECK(setup.page()==WifiSetupPage::Networks && setup.count()==1);
    setup.accept(keys.accept({0,Key::Enter,KeyEdge::Down}));
    setup.accept(keys.accept({0,Key::Enter,KeyEdge::Up}));
    CHECK(setup.page()==WifiSetupPage::Password);
    CHECK(std::strcmp(setup.candidate().ssid,"picked-network")==0 && memory.writes==0);
}
static void native_runtime_handles_saved_boot_ip_change_and_ordinary_link_loss() {
    resetStation(50);
    ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved;
    CHECK(saved.remember(target()) && store.save(saved)==BlobResult::Ok); memory.writes=0;
    HomeState home; SessionState session;
    NetworkRuntime runtime(wifiStation(),wifiScan(),store,saved,home,session);
    runtime.tick(wifiStationObservation(),100); runtime.tick(wifiStationObservation(),101);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),102);
    CHECK(!home.online()); physicalIp(60); runtime.tick(wifiStationObservation(),103);
    CHECK(home.online() && memory.writes==0);
    const auto token=session.begin(); CHECK(session.transportConnected(token));
    CHECK(session.authenticated(token)); CHECK(session.negotiated(token)); CHECK(session.imagePresented(token));
    const auto context=home.context(); CHECK(home.observeDesktop(DesktopPhase::Ready,104,context));
    physicalIp(61); runtime.tick(wifiStationObservation(),105);
    CHECK(home.online() && home.context()!=context && !home.canConnect(105));
    CHECK(session.phase()==SessionPhase::Failed && !session.imagePresented(token));
    wifi_event_sta_disconnected_t disconnected{201}; associated=up=false; currentIp={};
    wifiEvent(WIFI_EVENT_STA_DISCONNECTED,&disconnected); runtime.tick(wifiStationObservation(),106);
    CHECK(!home.online()); runtime.tick(wifiStationObservation(),30100);
    wifiEvent(WIFI_EVENT_STA_STOP); runtime.tick(wifiStationObservation(),30101);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),30102);
    physicalIp(62); runtime.tick(wifiStationObservation(),30103);
    CHECK(home.online() && runtime.phase()==NetworkRuntimePhase::Online && memory.writes==0);
}
static void saved_network_presence_is_observed_beyond_the_copied_window() {
    resetStation(51); startStation(52); physicalIp(63); CHECK(wifiStationObservation().phase==StationPhase::Online);
    scanRecords.clear();
    for(unsigned i=0;i<12;++i) scanRecords.push_back(scanRecord("strong-network",-20));
    scanRecords.push_back(scanRecord("weak-saved-network",-80));
    WifiScanKnown known; known.count=2; std::strcpy(known.ssids[0],"absent-network");
    std::strcpy(known.ssids[1],"weak-saved-network");
    CHECK(wifiScan().start(120,50,known)); runScanTask(); const auto result=wifiScan().observe(51);
    CHECK(result.phase==WifiScanPhase::Ready && result.total==13 && result.count==10);
    CHECK(result.knownComplete && result.knownPresent==2);
    CHECK(std::strcmp(result.entries[9].ssid,"weak-saved-network")!=0);
    WifiScanKnown invalid; invalid.count=9;
    CHECK(!wifiScan().start(121,52,invalid));
    invalid.count=1; std::memset(invalid.ssids[0],'x',sizeof invalid.ssids[0]);
    CHECK(!wifiScan().start(121,52,invalid));
}
static void cancelled_record_collection_releases_the_remaining_driver_list() {
    scanRecords={scanRecord("first",-20),scanRecord("second",-30),scanRecord("third",-40)};
    CHECK(wifiScan().start(122,53)); const auto cleared=listClears;
    duringRecord=[] { wifiScan().cancel(122); };
    runScanTask(); const auto cancelled=wifiScan().observe(54);
    CHECK(cancelled.phase==WifiScanPhase::Cancelled && !cancelled.knownComplete && cancelled.knownPresent==0);
    CHECK(cancelled.count==0 && !scanListHeld && listClears==cleared+1);
}
static void native_recovery_connects_only_to_actually_observed_saved_alternative() {
    resetStation(53);
    ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved;
    auto weak=target(); std::strcpy(weak.ssid,"weak-saved-network");
    auto absent=target(); std::strcpy(absent.ssid,"absent-network");
    CHECK(saved.remember(weak) && saved.remember(absent) && saved.remember(target()));
    CHECK(store.save(saved)==BlobResult::Ok); memory.writes=0;
    HomeState home; SessionState session;
    NetworkRuntime runtime(wifiStation(),wifiScan(),store,saved,home,session);
    runtime.tick(wifiStationObservation(),60); runtime.tick(wifiStationObservation(),61);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),62);
    wifi_event_sta_disconnected_t rejected{201}; wifiEvent(WIFI_EVENT_STA_DISCONNECTED,&rejected);
    runtime.tick(wifiStationObservation(),63);
    wifiEvent(WIFI_EVENT_STA_STOP); runtime.tick(wifiStationObservation(),64);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),65);
    CHECK(scanTask);
    scanRecords.clear(); for(unsigned i=0;i<12;++i) scanRecords.push_back(scanRecord("unrelated",-20));
    scanRecords.push_back(scanRecord("weak-saved-network",-80)); runScanTask();
    runtime.tick(wifiStationObservation(),66); wifiEvent(WIFI_EVENT_STA_STOP);
    runtime.tick(wifiStationObservation(),67);
    CHECK(std::strcmp(reinterpret_cast<const char*>(configuration.sta.ssid),"weak-saved-network")==0);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),68);
    associated=up=true; currentIp.ip.addr=64; std::strcpy(reinterpret_cast<char*>(ap.ssid),"weak-saved-network");
    gotIp(64); runtime.tick(wifiStationObservation(),69);
    CHECK(home.online() && saved.preferred==0 && memory.writes==1);
}
static void native_pending_change_waits_for_session_cleanup_and_forget_preserves_live_link() {
    resetStation(60);
    ProfileMemory memory; WifiSettingsStore store(memory); WifiProfiles saved; HomeState home; SessionState session;
    NetworkRuntime runtime(wifiStation(),wifiScan(),store,saved,home,session); SessionNetworkSetup setup(runtime);
    runtime.pause(true); CHECK(runtime.choose(target(),80)); runtime.tick(wifiStationObservation(),81);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),82);
    physicalIp(70); runtime.tick(wifiStationObservation(),83); CHECK(home.online());
    const auto token=session.begin(); CHECK(session.transportConnected(token)); CHECK(session.authenticated(token));
    CHECK(session.negotiated(token)); CHECK(session.imagePresented(token));
    auto next=target(); std::strcpy(next.ssid,"next-session-network");
    const auto request=setup.prepare(next,true,token); CHECK(request && setup.confirm(request,token));
    const auto stopBefore=stops; const auto writeBefore=memory.writes;
    setup.tick(85); CHECK(stops==stopBefore && memory.writes==writeBefore && session.phase()==SessionPhase::Active);
    CHECK(session.requestClose(token) && session.closed(token)); setup.tick(86); CHECK(stops==stopBefore);
    setup.sessionReleased(token); setup.tick(87); CHECK(stops==stopBefore+1);
    wifiEvent(WIFI_EVENT_STA_STOP); runtime.tick(wifiStationObservation(),88);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),89);
    associated=up=true; currentIp.ip.addr=71; std::strcpy(reinterpret_cast<char*>(ap.ssid),next.ssid);
    gotIp(71); runtime.tick(wifiStationObservation(),90); CHECK(home.online() && saved.find(next.ssid)>=0);
    const auto nextToken=session.begin(); CHECK(session.transportConnected(nextToken)); CHECK(session.authenticated(nextToken));
    CHECK(session.negotiated(nextToken)); CHECK(session.imagePresented(nextToken));
    CHECK(saved.forget(static_cast<unsigned>(saved.find(next.ssid))) && store.save(saved)==BlobResult::Ok);
    const auto stopAtForget=stops; const auto writesAtForget=memory.writes;
    CHECK(runtime.forgottenActive(next.ssid,true,91)); runtime.tick(wifiStationObservation(),92);
    CHECK(home.online() && session.phase()==SessionPhase::Active && stops==stopAtForget);
    CHECK(!runtime.activeProfile().ssid[0] && saved.find(next.ssid)==-1);
    associated=up=false; currentIp={}; wifi_event_sta_disconnected_t lost{201};
    wifiEvent(WIFI_EVENT_STA_DISCONNECTED,&lost); runtime.pause(false); runtime.tick(wifiStationObservation(),93);
    CHECK(scanTask); scanRecords={scanRecord("unrelated",-20)}; runScanTask();
    runtime.tick(wifiStationObservation(),94);
    CHECK(!home.online() && saved.find(next.ssid)==-1 && memory.writes==writesAtForget);
}
static void access_editor_preserves_the_native_link_and_active_session() {
    resetStation(100);
    ProfileMemory networkMemory,accessMemory; WifiSettingsStore networks(networkMemory); WifiProfiles saved;
    HomeState home; SessionState session; NetworkRuntime runtime(wifiStation(),wifiScan(),networks,saved,home,session);
    runtime.pause(true); CHECK(runtime.choose(target(),101)); runtime.tick(wifiStationObservation(),102);
    wifiEvent(WIFI_EVENT_STA_START); runtime.tick(wifiStationObservation(),103);
    physicalIp(70); runtime.tick(wifiStationObservation(),104); CHECK(home.online());
    CHECK(home.observeHost(HostPhase::Running,104,home.context()));
    CHECK(home.observeDesktop(DesktopPhase::Ready,104,home.context()));
    const auto token=session.begin(); CHECK(session.transportConnected(token) && session.authenticated(token));
    CHECK(session.negotiated(token) && session.imagePresented(token));
    AccessSettings live; std::strcpy(live.desktopPin,"previous-code"); const auto sessionAccess=live;
    AccessSettingsStore store(accessMemory); AccessSetup editor(store,live); CHECK(editor.open(AccessGroup::Desktop,""));
    const auto radioStops=stops,radioConnects=connects,context=home.context();
    for(const char* p="-new";*p;++p) {
        LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*p; editor.accept(key,editor.view(true).identity);
    }
    LocalKey enter{}; enter.event={0,Key::Enter,KeyEdge::Down}; editor.accept(enter,editor.view(true).identity);
    CHECK(accessMemory.writes==0 && std::strcmp(live.desktopPin,"previous-code")==0);
    editor.accept(enter,editor.view(true).identity); runtime.tick(wifiStationObservation(),105);
    CHECK(editor.outcome()==AccessOutcome::Saved && std::strcmp(live.desktopPin,"previous-code-new")==0);
    AccessSettings loaded; CHECK(store.load(loaded)==BlobResult::Ok && std::strcmp(loaded.desktopPin,live.desktopPin)==0);
    CHECK(std::strcmp(sessionAccess.desktopPin,"previous-code")==0 && home.context()==context && home.canConnect(105));
    CHECK(session.phase()==SessionPhase::Active && home.online() && stops==radioStops && connects==radioConnects);
}
static void local_application_drives_native_scan_edit_test_save_and_background_observation() {
    resetStation(110);
    ProfileMemory networkMemory,accessMemory; WifiSettingsStore networks(networkMemory); WifiProfiles saved;
    AccessSettings access; AccessSettingsStore credentials(accessMemory); AccessSetup accessSetup(credentials,access);
    HomeState home; SessionState session; NetworkRuntime runtime(wifiStation(),wifiScan(),networks,saved,home,session);
    WifiSetup setup(networks,saved); WifiSetupScan binding(setup,wifiScan()); SessionNetworkSetup pending(runtime);
    LocalApplication app(home,runtime,setup,accessSetup,pending,"sample-8089.app.github.dev"); LocalKeys keys;
    std::uint32_t now=200;
    const auto pump=[&] { runtime.tick(wifiStationObservation(),now++); binding.tick(now++); app.tick(now++); };
    const auto press=[&](Key key) {
        const auto shown=app.frame(now); app.accept(keys.accept({0,key,KeyEdge::Down}),shown,now++);
        app.accept(keys.accept({0,key,KeyEdge::Up}),shown,now++);
    };
    press(Key::Enter); pump(); CHECK(setup.page()==WifiSetupPage::Scanning && !scanTask);
    wifiEvent(WIFI_EVENT_STA_START); pump(); CHECK(scanTask);
    scanRecords={scanRecord("picked-network",-42)}; runScanTask(); pump();
    CHECK(setup.page()==WifiSetupPage::Networks); press(Key::Enter); CHECK(setup.page()==WifiSetupPage::Password);
    const auto connectsBefore=connects;
    for(const char* p="sample-pass";*p;++p) {
        LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*p; const auto shown=app.frame(now);
        app.accept(key,shown,now++); pump();
    }
    CHECK(connects==connectsBefore && networkMemory.writes==0); press(Key::Enter); pump();
    wifiEvent(WIFI_EVENT_STA_STOP); pump(); wifiEvent(WIFI_EVENT_STA_START); pump();
    associated=up=true; currentIp.ip.addr=81; std::strcpy(reinterpret_cast<char*>(ap.ssid),"picked-network"); gotIp(81); pump();
    CHECK(home.online() && saved.find("picked-network")>=0 && networkMemory.writes==1);
    CHECK(!runtime.automaticPaused() && std::holds_alternative<HomeView>(app.frame(now)));
    const auto token=session.begin(); CHECK(session.transportConnected(token) && session.authenticated(token));
    CHECK(session.negotiated(token) && session.imagePresented(token) && app.sessionAcquired(token));
    app.gesture(ControlGesture::Open); for(unsigned i=0;i<3;++i) press(Key::Tab);
    press(Key::Enter); press(Key::Enter); for(unsigned i=0;i<3;++i) press(Key::Tab); press(Key::Enter);
    CHECK(std::get<AccessView>(app.frame(now)).inSession); const auto radioStops=stops;
    for(const char* p="sample-code";*p;++p) {
        LocalKey key{}; key.event={0,Key::A,KeyEdge::Down}; key.text=*p; const auto shown=app.frame(now);
        app.accept(key,shown,now++); pump();
    }
    press(Key::Enter); const auto context=home.context(); press(Key::Enter); pump();
    CHECK(accessSetup.outcome()==AccessOutcome::Saved && home.context()!=context && home.online());
    CHECK(session.phase()==SessionPhase::Active && stops==radioStops && accessMemory.writes==1);
}
int main() {
    checked_initialization_and_no_implicit_radio_start();
    intent_and_ip_event_are_not_verified_connectivity();
    stopped_barrier_and_deferred_connect();
    native_arrays_accept_full_boundaries();
    connect_failure_is_observable();
    delayed_ip_hints_do_not_discard_current_verified_connectivity();
    ip_change_during_verification_cannot_publish_stale_online();
    a_hint_between_verification_and_publication_cannot_escape_as_old_online();
    repeated_stop_reuses_the_pending_barrier();
    real_adapter_transaction_home_and_store_work_together();
    scan_only_radio_never_connects_and_bounded_results_reach_picker();
    online_scan_preserves_link_and_empty_scan_is_successful();
    cancelled_worker_cannot_publish_or_be_overtaken();
    scan_timeout_wrap_and_stop_wait_for_cleanup();
    real_scan_binding_routes_keyboard_to_the_detected_network();
    failed_scan_stop_remains_diagnostic_after_worker_finishes();
    failed_scan_radio_start_allows_clean_retry();
    native_runtime_handles_saved_boot_ip_change_and_ordinary_link_loss();
    saved_network_presence_is_observed_beyond_the_copied_window();
    cancelled_record_collection_releases_the_remaining_driver_list();
    native_recovery_connects_only_to_actually_observed_saved_alternative();
    native_pending_change_waits_for_session_cleanup_and_forget_preserves_live_link();
    access_editor_preserves_the_native_link_and_active_session();
    local_application_drives_native_scan_edit_test_save_and_background_observation();
    scan_failures_are_visible_and_driver_lists_are_freed();
    std::puts("Native station adapter: 25 replay scenarios passed, including actual application/scan/setup/runtime/session/Home/store/access composition (simulated IDF I/O, not radio qualification).");
}
