#include "csos/diagnostic_document.hpp"
#include "csos/text_wrap.hpp"
#include "csos/control_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <type_traits>
#include <utility>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static_assert(std::is_same_v<decltype(std::declval<const DiagnosticDocument&>().view()),const DiagnosticDocumentView&>,
              "Reading document metadata must not copy a complete page onto the application task stack");
static unsigned width(const char* text,bool){return unsigned(std::strlen(text)*8);}
static void press(DiagnosticDocument& doc,Key key){const auto view=doc.view();doc.accept(LocalKey{{0,key,KeyEdge::Down}},view);}
static std::vector<std::string> content(DiagnosticDocument& doc){
    std::vector<std::string> out;const auto first=doc.view();CHECK(first.revision && first.page==0 && first.pages && first.pages<128);
    for(unsigned n=0;n<first.pages;++n){const auto view=doc.view();CHECK(view.page==n && view.rows && view.rows<=(view.inSession?3u:4u));
        std::string text=view.title;for(unsigned i=0;i<view.rows;++i){CHECK(width(view.lines[i],view.inSession)<=(view.inSession?194u:268u));text+='|';text+=view.lines[i];}out.push_back(text);press(doc,Key::Period);}
    CHECK(doc.view().page==0);return out;
}
static DiagnosticFacts full(){
    DiagnosticFacts f;f.home.online=true;f.home.hostFresh=f.home.desktopFresh=true;f.home.host=HostPhase::Running;f.home.desktop=DesktopPhase::Ready;
    f.batteryPercent=73;f.device.available=f.device.detailedAvailable=f.device.chipTemperatureValid=true;
    f.device.cpuPercent=42;f.device.freeInternalBytes=50123;f.device.minimumInternalBytes=40012;f.device.largestInternalBytes=12345;
    f.device.detailedUs=7500000000ULL;f.device.resetReason=3;f.device.chipCelsius=37.5f;
    f.rssi=-42;f.channel=11;f.address=0x04030201;f.frameReady=true;f.videoSample=true;f.fps=15.5f;f.receivedKiBs=125;return f;
}
static void source_sections_keep_live_measurements_separate_and_zero_is_measured(){
    DiagnosticDocument doc(width);doc.update(full(),{});CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,false));const auto pages=content(doc);
    CHECK(pages==std::vector<std::string>({"Connection|Wi-Fi: connected|Codespace: Running|Desktop: Ready",
        "Cardputer|Battery: 73%|Local CPU: 42%|Free heap: 48 KiB|Chip: 37.5 C",
        "Memory|Minimum: 39 KiB|Largest block: 12 KiB","Wi-Fi|Signal: -42 dBm|Channel: 11|IP: 1.2.3.4","Boot|Uptime: 125 min|Reset code: 3"}));
    CHECK(doc.open(DiagnosticDocumentKind::Measures,false) && content(doc)==pages);
    CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,true));const auto small=content(doc);
    CHECK(small.size()==7 && small[0]=="Connection|Wi-Fi: connected|Desktop: ready" && small[5]=="Video|15.5 FPS|125 KiB/s received");
    auto zero=full();zero.device.cpuPercent=0;zero.batteryPercent=0;zero.device.freeInternalBytes=0;zero.device.chipCelsius=0;zero.fps=0;zero.receivedKiBs=0;
    doc.update(zero,{});CHECK(doc.open(DiagnosticDocumentKind::Measures,false));const auto zeroPages=content(doc);
    CHECK(zeroPages[1]=="Cardputer|Battery: 0%|Local CPU: 0%|Free heap: 0 KiB|Chip: 0.0 C");
}
static void unknown_stale_facts_are_not_fabricated_device_or_linux_measurements(){
    DiagnosticDocument doc(width);CHECK(doc.open(DiagnosticDocumentKind::Measures,false));const auto pages=content(doc);
    CHECK(pages==std::vector<std::string>({"Connection|Wi-Fi: disconnected|Codespace: Waiting for network|Desktop: Waiting for network",
        "Cardputer|Battery: --|Local CPU: --|Free heap: --|Chip: --"}));
    auto f=full();f.home.hostFresh=f.home.desktopFresh=false;f.device.chipTemperatureValid=false;doc.update(f,{});
    CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,false));const auto stale=content(doc);CHECK(stale[0].find("Unknown")!=std::string::npos && stale[1].find("Chip: --")!=std::string::npos);
    CHECK(doc.open(DiagnosticDocumentKind::DeviceInfo,false));const auto info=content(doc);
    CHECK(info==std::vector<std::string>({"Device information|Device: Cardputer ADV|TFT: 320 x 240|HUD: 240 x 135|Stylus: not calibrated"}));
    f.calibrationValid=true;doc.update(f,{});CHECK(doc.view().lines[3]==std::string("Stylus: calibrated (9+8)"));
}
static void events_are_bounded_source_history_with_independent_page_sections(){
    DiagnosticLog log;CHECK(log.fault(DiagnosticArea::Storage,DiagnosticFault::StorageCommit,7,1000));CHECK(log.session(DiagnosticExit::Jpeg,2300,{3,4}));
    DiagnosticDocument doc(width);doc.update({},log.snapshot());CHECK(doc.open(DiagnosticDocumentKind::Events,false));const auto pages=content(doc);
    CHECK(pages==std::vector<std::string>({"Recent events|+0:02 Session|JPEG decode failed [16]","Recent events|+0:01 Settings storage|Commit failed [7]"}));
    CHECK(doc.view().logRevision==log.snapshot().revision);doc.update({},{});CHECK(content(doc)==std::vector<std::string>({"Recent events|No fault recorded"}));
}
static void source_navigation_is_current_copy_bound_and_cached_updates_do_not_churn(){
    DiagnosticDocument absent;CHECK(!absent.open(DiagnosticDocumentKind::Diagnostics,false));
    DiagnosticDocument doc(width);auto f=full();doc.update(f,{});CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,true));const auto first=doc.view();
    doc.update(f,{});CHECK(doc.view().revision==first.revision);f.device.sampledUs+=1000000;f.device.temperatureUs+=1000000;doc.update(f,{});CHECK(doc.view().revision==first.revision);
    press(doc,Key::Comma);CHECK(doc.view().page==doc.view().pages-1);CHECK(!doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},first));
    press(doc,Key::Slash);CHECK(doc.view().page==0);press(doc,Key::Tab);CHECK(doc.view().page==1);press(doc,Key::Semicolon);CHECK(doc.view().page==0);
    const auto current=doc.view();CHECK(!doc.accept(LocalKey{{0,Key::Enter,KeyEdge::Down}},current));
    f.frameReady=false;doc.update(f,{});CHECK(doc.view().revision!=current.revision && std::strcmp(doc.view().lines[1],"Desktop: waiting for")==0 && std::strcmp(doc.view().lines[2],"image")==0);
    doc.close();CHECK(!doc.view().revision && !doc.accept(LocalKey{{0,Key::Slash,KeyEdge::Down}},current));CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,false) && doc.view().page==0);
}
static void bounded_measured_wrap_retains_long_words_and_final_tail(){
    std::vector<std::string> rows;
    CHECK(wrapText("abc  defghijklmnopqr tail",false,48,width,[&](const char* text){rows.emplace_back(text);return true;}));
    CHECK(rows==std::vector<std::string>({"abc","defghi","jklmno","pqr","tail"}));
    rows.clear();CHECK(!wrapText("W",false,7,width,[&](const char* text){rows.emplace_back(text);return true;}));CHECK(rows.empty());
    CHECK(!wrapText("abc def",false,24,width,[&](const char* text){rows.emplace_back(text);return false;}));CHECK(rows==std::vector<std::string>({"abc"}));
}
static void live_values_do_not_cancel_visible_navigation_but_old_pages_stay_stale(){
    DiagnosticDocument doc(width);auto facts=full();doc.update(facts,{});
    CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,false));press(doc,Key::Period);
    const auto visible=doc.view();++facts.device.cpuPercent;doc.update(facts,{});
    CHECK(doc.view().revision!=visible.revision);
    CHECK(doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},visible));
    CHECK(doc.view().page==2);
    CHECK(!doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},visible));
    doc.close();CHECK(doc.open(DiagnosticDocumentKind::Diagnostics,false));press(doc,Key::Period);
    CHECK(doc.view().page==visible.page);
    CHECK(!doc.accept(LocalKey{{0,Key::Period,KeyEdge::Down}},visible));
}
static void control_http_does_not_invent_an_upstream_access_role(){
    ControlDiagnostic result;result.serial=1;result.operation=ControlOperation::Probe;result.fault=ControlFault::ServiceForbidden;
    result.http=403;result.nativeError=-77;DiagnosticLog log;CHECK(log.control(result,2000));
    DiagnosticDocument doc(width);doc.update({},log.snapshot());CHECK(doc.open(DiagnosticDocumentKind::Events,false));
    auto pages=content(doc);std::string text;for(const auto& p:pages)text+=p;
    CHECK(text.find("Service access forbidden")!=std::string::npos && text.find("HTTP: 403")!=std::string::npos && text.find("Native error: -77")!=std::string::npos && text.find("GitHub")==std::string::npos);
    result.operation=ControlOperation::Status;result.fault=ControlFault::OperationFailed;result.nativeError=0;CHECK(log.control(result,3000));
    doc.update({},log.snapshot());CHECK(doc.open(DiagnosticDocumentKind::Events,false));pages=content(doc);text.clear();for(const auto& p:pages)text+=p;
    CHECK(text.find("GitHub HTTP 403")!=std::string::npos && text.find("Service access forbidden")==std::string::npos);
}
int main(){source_sections_keep_live_measurements_separate_and_zero_is_measured();unknown_stale_facts_are_not_fabricated_device_or_linux_measurements();
    live_values_do_not_cancel_visible_navigation_but_old_pages_stay_stale();
    events_are_bounded_source_history_with_independent_page_sections();source_navigation_is_current_copy_bound_and_cached_updates_do_not_churn();bounded_measured_wrap_retains_long_words_and_final_tail();control_http_does_not_invent_an_upstream_access_role();
    std::puts("PASS source diagnostic documents: source sections, real/unknown facts, separate bounded events, two-screen pages and stable current-copy navigation");}
