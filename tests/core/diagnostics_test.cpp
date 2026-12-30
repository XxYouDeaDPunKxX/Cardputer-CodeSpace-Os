#include "csos/diagnostics.hpp"
#include "csos/control_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static void source_latest_severity_first_boot_and_explicit_cause_are_preserved(){
    DiagnosticLog log;CHECK(!log.snapshot().count && !log.snapshot().notice);
    CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,201,10,{3,4},DiagnosticSeverity::Warning));
    const auto first=log.snapshot();CHECK(first.count==1 && first.notice && first.events[0].detail==201);
    CHECK(first.events[0].identity.context==3 && first.events[0].identity.attempt==4);
    CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiAssociation,202,11,{5,6},DiagnosticSeverity::Warning));
    CHECK(log.snapshot().count==1 && log.snapshot().events[0].code==unsigned(DiagnosticFault::WifiAssociation));
    CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiRestore,203,12,{7,8}));
    const auto higher=log.snapshot();CHECK(!log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,9,13,{},DiagnosticSeverity::Warning));
    CHECK(!log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiScan,9,14,{},DiagnosticSeverity::Error,true));
    CHECK(log.snapshot().revision==higher.revision && log.snapshot().events[0].detail==203);
    CHECK(first.events[0].detail==201 && first.events[0].identity.context==3); // Snapshot is independent.
    CHECK(log.fault(DiagnosticArea::Boot,DiagnosticFault::BootVideo,1,20,{},DiagnosticSeverity::Warning));
    CHECK(!log.fault(DiagnosticArea::Boot,DiagnosticFault::BootWorker,2,21));
    CHECK(log.snapshot().events[0].code==unsigned(DiagnosticFault::BootVideo));
}
static void source_session_notices_do_not_replace_a_retained_error(){
    DiagnosticLog log;
    for(auto exit:{DiagnosticExit::None,DiagnosticExit::User,DiagnosticExit::Peer,DiagnosticExit::Replaced})CHECK(!log.session(exit,1));
    CHECK(!log.snapshot().count && !log.snapshot().notice);
    CHECK(log.session(DiagnosticExit::ServerClosed,2,{3,4}));
    CHECK(log.snapshot().events[0].severity==DiagnosticSeverity::Warning && log.snapshot().events[0].identity.attempt==4);
    CHECK(log.session(DiagnosticExit::Jpeg,3,{3,5}));
    const auto fault=log.snapshot();CHECK(!log.session(DiagnosticExit::ConnectionLost,4) && !log.session(DiagnosticExit::Peer,5));
    CHECK(log.snapshot().revision==fault.revision && log.snapshot().events[0].code==unsigned(DiagnosticExit::Jpeg));
    CHECK(log.session(DiagnosticExit::Lossless,6) && log.snapshot().count==1);
}
static void six_fixed_areas_sort_by_acceptance_not_wrapping_milliseconds(){
    DiagnosticLog log;
    CHECK(log.fault(DiagnosticArea::Boot,DiagnosticFault::BootHud,0,0xfffffff0u));
    CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,1,0xfffffff1u));
    CHECK(log.fault(DiagnosticArea::Storage,DiagnosticFault::StorageRead,2,0xfffffff2u));
    CHECK(log.fault(DiagnosticArea::Cloud,DiagnosticFault::CloudRequest,403,0));
    CHECK(log.fault(DiagnosticArea::Input,DiagnosticFault::InputQueue,'K',0));
    CHECK(log.session(DiagnosticExit::ReceiveIdle,1,{8,9}));
    auto snapshot=log.snapshot();CHECK(snapshot.count==6 && snapshot.events[0].area==DiagnosticArea::Session && snapshot.events[5].area==DiagnosticArea::Boot);
    CHECK(snapshot.events[1].area==DiagnosticArea::Input && snapshot.events[2].area==DiagnosticArea::Cloud);
    for(unsigned n=0;n<100;++n)CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiScan,n,n));
    snapshot=log.snapshot();CHECK(snapshot.count==6 && snapshot.events[0].area==DiagnosticArea::Wifi && snapshot.events[0].detail==99);
    for(unsigned i=1;i<6;++i)CHECK(snapshot.events[i-1].order>snapshot.events[i].order);
}
static void only_the_displayed_notice_revision_is_acknowledged(){
    DiagnosticLog log;CHECK(!log.markRead(0));
    CHECK(log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,1,1));const auto shown=log.snapshot();
    CHECK(log.fault(DiagnosticArea::Cloud,DiagnosticFault::CloudRequest,401,2));
    CHECK(!log.markRead(shown.revision) && log.snapshot().notice);
    const auto current=log.snapshot();CHECK(log.markRead(current.revision) && !log.snapshot().notice && log.snapshot().count==2);
    CHECK(!log.fault(DiagnosticArea::Cloud,DiagnosticFault::CloudRequest,403,3,{},DiagnosticSeverity::Warning));
    CHECK(!log.snapshot().notice && log.snapshot().revision==current.revision);
    CHECK(log.fault(DiagnosticArea::Storage,DiagnosticFault::StorageVerify,0,4,{},DiagnosticSeverity::Error,false,false));
    CHECK(!log.snapshot().notice && log.snapshot().count==3);
}
static void taxonomy_and_invalid_inputs_are_not_confused(){
    DiagnosticLog log;
    CHECK(!log.fault(DiagnosticArea::Session,DiagnosticFault::WifiLost,0,0));
    CHECK(!log.fault(DiagnosticArea::Count,DiagnosticFault::WifiLost,0,0));
    CHECK(!log.fault(DiagnosticArea::Wifi,DiagnosticFault::BootHud,0,0));
    CHECK(!log.fault(DiagnosticArea::Wifi,DiagnosticFault::None,0,0));
    CHECK(!log.fault(DiagnosticArea::Wifi,DiagnosticFault::WifiLost,0,0,{},DiagnosticSeverity(255)));
    CHECK(!log.session(DiagnosticExit(255),0) && !log.snapshot().revision);
    CHECK(std::strcmp(diagnosticAreaText(DiagnosticArea::Storage),"Settings storage")==0);
    CHECK(std::strcmp(diagnosticFaultText(DiagnosticFault::StorageCommit),"Commit failed")==0);
    CHECK(std::strcmp(diagnosticFaultText(DiagnosticFault::WifiRestore),"Network restore failed")==0);
    CHECK(std::strcmp(diagnosticExitText(DiagnosticExit::Jpeg),"JPEG decode failed")==0);
    CHECK(diagnosticExitSeverity(DiagnosticExit::Replaced)==DiagnosticSeverity::Notice && diagnosticExitSeverity(DiagnosticExit::ConnectionLost)==DiagnosticSeverity::Warning);
    CHECK(!diagnosticAreaText(DiagnosticArea::Count)[0] && !diagnosticFaultText(DiagnosticFault(255))[0] && !diagnosticExitText(DiagnosticExit(255))[0]);
}
static void control_cause_keeps_http_native_error_and_origin_independent(){
    DiagnosticLog log;ControlDiagnostic result;result.serial=1;result.context=3;result.request=7;
    result.operation=ControlOperation::Probe;result.fault=ControlFault::ServiceForbidden;result.http=403;result.nativeError=-77;
    CHECK(log.control(result,100));const auto event=log.snapshot().events[0];
    CHECK(event.code==unsigned(DiagnosticFault::CloudAccess) && event.detail==int(ControlFault::ServiceForbidden) && event.http==403 && event.nativeError==-77);
    CHECK(event.identity.context==3 && event.identity.attempt==7);
    result.operation=ControlOperation::Status;result.fault=ControlFault::OperationFailed;result.nativeError=0;
    CHECK(log.control(result,101) && log.snapshot().events[0].code==unsigned(DiagnosticFault::CloudRequest));
    result.fault=ControlFault::None;CHECK(!log.control(result,102) && log.snapshot().revision==2);
}
static void native_owner_failures_are_not_mislabeled_as_user_disconnects(){
    DiagnosticLog log;
    for(auto exit:{DiagnosticExit::Display,DiagnosticExit::DisplayLight,DiagnosticExit::Memory,DiagnosticExit::Authentication,DiagnosticExit::PinRejected,DiagnosticExit::Cleanup,DiagnosticExit::SessionStart}) {
        CHECK(log.session(exit,20,{2,7}) && log.snapshot().events[0].severity==DiagnosticSeverity::Error && diagnosticExitText(exit)[0]);
    }
    CHECK(std::strcmp(diagnosticExitText(DiagnosticExit::Cleanup),"Session cleanup unverified")==0);
}
int main(){native_owner_failures_are_not_mislabeled_as_user_disconnects();control_cause_keeps_http_native_error_and_origin_independent();source_latest_severity_first_boot_and_explicit_cause_are_preserved();source_session_notices_do_not_replace_a_retained_error();
    six_fixed_areas_sort_by_acceptance_not_wrapping_milliseconds();only_the_displayed_notice_revision_is_acknowledged();taxonomy_and_invalid_inputs_are_not_confused();
    std::printf("PASS source retained diagnostics: fixed six areas, severity/first cause, copied identity, wrap-safe newest order and current notice read; event=%zu log=%zu snapshot=%zu bytes\n",sizeof(DiagnosticEvent),sizeof(DiagnosticLog),sizeof(DiagnosticSnapshot));}
