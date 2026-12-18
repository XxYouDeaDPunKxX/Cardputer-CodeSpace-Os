#include "csos/control_runtime.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct Port : ControlPort {
    std::vector<ControlJob> jobs; std::vector<ControlResult> results; bool reject=false;
    bool submit(const ControlJob& job) override { if(reject) return false; jobs.push_back(job); return true; }
    bool poll(ControlResult& out) override {
        if(results.empty()) return false;
        out=results.front(); results.erase(results.begin()); return true;
    }
    void result(bool ok,HostPhase host=HostPhase::Unknown,int http=200,bool auth=false,bool limited=false,std::uint32_t wait=0) {
        CHECK(!jobs.empty()); const auto& job=jobs.back(); ControlResult r;
        r.operation=job.operation; r.request=job.request; r.context=job.context; r.ok=ok; r.host=host;
        r.http=http; r.authRejected=auth; r.rateLimited=limited; r.retryAfterMs=wait; results.push_back(r);
    }
};
struct Path {
    HomeState home; Port port; AccessSettings access; ControlRuntime runtime{home,port,access,"sample-8089.app.github.dev"};
    Path() {
        std::strcpy(access.name,"sample"); std::strcpy(access.githubToken,"sample-token");
        std::strcpy(access.serviceUser,"sample-user"); std::strcpy(access.servicePassword,"sample-password");
        std::strcpy(access.desktopPin,"sample-code");
    }
};
static void verified_status_then_probe_keeps_explicit_entry_and_separate_facts() {
    Path p; p.runtime.tick(0,false,false); CHECK(p.port.jobs.empty());
    p.home.network(true); p.runtime.tick(1,false,false);
    CHECK(p.port.jobs.size()==1 && p.port.jobs.back().operation==ControlOperation::Status && p.runtime.busy());
    p.runtime.tick(2,false,false); CHECK(p.port.jobs.size()==1);
    p.port.result(true,HostPhase::Running); p.runtime.tick(3,false,false);
    CHECK(p.home.host()==HostPhase::Running && !p.home.canConnect(3));
    CHECK(p.port.jobs.size()==2 && p.port.jobs.back().operation==ControlOperation::Probe);
    p.port.result(true); p.runtime.tick(4,false,false); CHECK(p.home.canConnect(4) && !p.runtime.busy());
    CHECK(p.port.jobs.size()==2 && !p.home.lifecyclePending());
}
static void unavailable_github_does_not_prevent_an_independent_authenticated_desktop() {
    Path p; p.home.network(true); p.runtime.tick(100,false,false);
    p.port.result(false,HostPhase::Unknown,401); p.runtime.tick(101,false,false);
    CHECK(p.runtime.githubBlocked() && p.port.jobs.back().operation==ControlOperation::Probe);
    p.port.result(true); p.runtime.tick(102,false,false); CHECK(p.home.canConnect(102) && p.home.host()==HostPhase::Unknown);
    p.runtime.tick(15200,false,false); CHECK(p.port.jobs.back().operation==ControlOperation::Probe);
}
static void paused_and_live_session_ownership_prevent_new_requests() {
    Path p; p.home.network(true); p.runtime.tick(1,true,false); CHECK(p.port.jobs.empty());
    CHECK(!p.runtime.request(ControlOperation::Start,1,"sample-network"));
    p.runtime.tick(2,false,true); CHECK(p.port.jobs.empty());
    CHECK(!p.runtime.request(ControlOperation::Probe,2,"sample-network"));
    p.runtime.tick(3,false,false); CHECK(p.port.jobs.size()==1);
    p.port.result(true,HostPhase::Running); p.runtime.tick(4,true,false);
    CHECK(!p.runtime.busy() && p.home.host()==HostPhase::Running && p.port.jobs.size()==1);
}
static void lifecycle_acceptance_is_staged_and_never_becomes_readiness() {
    Path p; p.home.network(true); p.runtime.tick(100,true,false);
    CHECK(p.home.observeHost(HostPhase::Stopped,100,p.home.context()));
    p.runtime.tick(100,false,true); CHECK(!p.runtime.request(ControlOperation::Start,100,"sample-network"));
    p.runtime.tick(101,false,false); // A status check owns the worker until its reply.
    p.port.result(true,HostPhase::Stopped); p.runtime.tick(102,false,false); CHECK(!p.runtime.busy());
    const auto context=p.home.context(); p.port.reject=true;
    CHECK(!p.runtime.request(ControlOperation::Start,103,"sample-network"));
    CHECK(p.home.context()==context && !p.home.lifecyclePending() && p.home.host()==HostPhase::Stopped);
    p.port.reject=false; CHECK(p.runtime.request(ControlOperation::Start,104,"sample-network"));
    CHECK(p.home.lifecyclePending() && p.home.context()!=context && !p.home.canConnect(104));
    CHECK(p.port.jobs.back().context==p.home.context() && p.port.jobs.back().operation==ControlOperation::Start);
    p.port.result(true); p.runtime.tick(105,false,false);
    CHECK(p.home.lifecyclePending() && p.home.host()==HostPhase::Unknown && p.port.jobs.back().operation==ControlOperation::Status);
    p.port.result(true,HostPhase::Running); p.runtime.tick(106,false,false);
    CHECK(!p.home.lifecyclePending() && !p.home.canConnect(106) && p.port.jobs.back().operation==ControlOperation::Probe);
}
static void stop_requires_fresh_state_and_confirmation_and_carries_observed_identity() {
    Path p; p.home.network(true); p.runtime.tick(1,true,false);
    CHECK(p.home.observeHost(HostPhase::Running,1,p.home.context()));
    p.runtime.tick(2,false,false); p.port.result(true,HostPhase::Running); p.runtime.tick(3,true,false);
    p.runtime.tick(4,false,true); CHECK(!p.runtime.request(ControlOperation::Stop,4,"sample-network",true));
    p.runtime.tick(5,true,false); CHECK(!p.runtime.request(ControlOperation::Stop,5,"sample-network",true));
    // Clear automatic due work without opening another probe.
    p.access.serviceUser[0]=0; p.runtime.tick(6,false,false);
    CHECK(!p.runtime.request(ControlOperation::Stop,6,"sample-network",false));
    CHECK(!p.runtime.request(ControlOperation::Stop,31010,"sample-network",true));
    CHECK(p.home.observeHost(HostPhase::Running,31011,p.home.context()));
    CHECK(p.runtime.request(ControlOperation::Stop,31012,"sample-network",true));
    const auto& job=p.port.jobs.back(); CHECK(job.hostObservedAt==31011 && std::strcmp(job.network,"sample-network")==0);
    p.port.result(false,HostPhase::Unknown,403); p.runtime.tick(31013,true,false); CHECK(!p.home.lifecyclePending());
}
static void stale_results_do_not_publish_or_release_a_newer_operation() {
    Path p; p.home.network(true); p.runtime.tick(1,false,false); const auto old=p.port.jobs.back();
    std::strcpy(p.access.githubToken,"new-token"); p.home.invalidate(); p.runtime.tick(2,false,false);
    CHECK(p.runtime.busy() && p.port.jobs.size()==1 && std::strcmp(old.access.githubToken,"sample-token")==0);
    p.port.result(true,HostPhase::Running); p.runtime.tick(3,false,false);
    CHECK(p.home.host()==HostPhase::Unknown && p.port.jobs.size()==2 && p.runtime.busy());
    ControlResult delayed; delayed.operation=old.operation; delayed.request=old.request; delayed.context=old.context; delayed.ok=true; delayed.host=HostPhase::Stopped;
    p.port.results.push_back(delayed); p.runtime.tick(4,false,false); CHECK(p.runtime.busy() && p.home.host()==HostPhase::Unknown);
    p.port.result(true,HostPhase::Stopped); p.runtime.tick(5,false,false); CHECK(!p.runtime.busy() && p.home.host()==HostPhase::Stopped);
}
static void rate_deadlines_survive_context_edits_manual_retry_and_clock_wrap() {
    Path p; p.access.serviceUser[0]=0; p.home.network(true); const std::uint32_t at=0xfffffff0u;
    p.runtime.tick(at,false,false); p.home.invalidate();
    p.port.result(false,HostPhase::Unknown,429,false,true,90000); p.runtime.tick(at+1,false,false);
    CHECK(!p.runtime.busy()); const auto jobs=p.port.jobs.size(); p.runtime.retry(at+2); p.home.invalidate();
    p.runtime.tick(at+89999,false,false); CHECK(p.port.jobs.size()==jobs);
    p.runtime.tick(at+90001,false,false); CHECK(p.port.jobs.size()==jobs+1);
    p.port.result(false,HostPhase::Unknown,429,false,true); p.runtime.tick(at+90002,false,false);
    p.runtime.tick(at+210001,false,false); CHECK(!p.runtime.busy());
    p.runtime.tick(at+210002,false,false); CHECK(p.runtime.busy()); // second minimum120s
}
static void non_rate_403_and_lifecycle_expiry_trigger_only_verification() {
    Path p; p.access.serviceUser[0]=0; p.home.network(true); p.runtime.tick(1,false,false);
    p.port.result(false,HostPhase::Unknown,403); p.runtime.tick(2,false,false);
    CHECK(!p.runtime.githubBlocked()); p.runtime.tick(15002,false,false); CHECK(p.runtime.busy());
    p.port.result(true,HostPhase::Stopped); p.runtime.tick(15003,false,false);
    CHECK(p.runtime.request(ControlOperation::Start,15004,"sample-network"));
    p.port.result(false,HostPhase::Unknown,500); p.runtime.tick(15005,true,false); CHECK(p.home.lifecyclePending());
    p.runtime.tick(45005,false,false); CHECK(!p.home.lifecyclePending());
    CHECK(p.port.jobs.back().operation==ControlOperation::Status);
    for(unsigned i=2;i<p.port.jobs.size();++i) CHECK(p.port.jobs[i].operation!=ControlOperation::Stop);
}
static void missing_identity_or_credentials_cannot_become_authenticated_checks() {
    Path p; p.home.network(true); p.access.name[0]='X'; p.access.desktopPin[0]=0;
    p.runtime.tick(1,false,false); CHECK(p.port.jobs.empty());
    CHECK(!p.runtime.request(ControlOperation::Status,2,"") && p.runtime.lastFault()==ControlFault::Configuration);
    CHECK(!p.runtime.request(ControlOperation::Probe,2,"") && p.port.jobs.empty());
}
static void exponential_backoff_saturates_and_large_advice_remains_bounded() {
    Path p; p.access.serviceUser[0]=0; p.home.network(true); std::uint32_t at=100;
    p.runtime.tick(at,false,false);
    for(const auto wait:{60000u,120000u,240000u,480000u,960000u,960000u}) {
        p.port.result(false,HostPhase::Unknown,429,false,true); p.runtime.tick(at+1,false,false);
        const auto before=p.port.jobs.size(); p.runtime.retry(at+2);
        p.runtime.tick(at+wait,false,false); CHECK(p.port.jobs.size()==before);
        p.runtime.tick(at+wait+1,false,false); CHECK(p.port.jobs.size()==before+1);
        at+=wait+1;
    }
    p.port.result(false,HostPhase::Unknown,429,false,true,0xffffffffu); p.runtime.tick(at+1,false,false);
    const auto before=p.port.jobs.size(); p.runtime.tick(at+0x7fffffffu,false,false); CHECK(p.port.jobs.size()==before);
    p.runtime.tick(at+0x80000000u,false,false); CHECK(p.port.jobs.size()==before+1);
}
static void rejected_or_manual_probe_failure_requires_explicit_retry() {
    for(bool auth:{false,true}) {
        Path p; p.access.name[0]=0; p.home.network(true); p.runtime.tick(1,false,false);
        CHECK(p.port.jobs.back().operation==ControlOperation::Probe);
        p.port.result(false,HostPhase::Unknown,0,auth); p.port.results.back().manualRetry=!auth;
        p.port.results.back().fault=ControlFault::Transport; p.runtime.tick(2,false,false);
        CHECK(p.runtime.probeBlocked() && p.home.desktop()==(auth?DesktopPhase::AccessRejected:DesktopPhase::Unavailable));
        CHECK(p.runtime.lastFault()==ControlFault::Transport); p.runtime.tick(16003,false,false); CHECK(p.port.jobs.size()==1);
        p.runtime.retry(16004); p.runtime.tick(16004,false,false); CHECK(p.port.jobs.size()==2);
        p.port.result(true); p.runtime.tick(16005,false,false); CHECK(p.home.canConnect(16005) && !p.runtime.probeBlocked());
    }
}
static void confirmed_stop_waits_for_session_cleanup_and_a_new_status_verification() {
    Path p; p.home.network(true); p.runtime.tick(1,false,false);
    p.port.result(true,HostPhase::Running); p.runtime.tick(2,true,false);
    p.runtime.tick(40000,false,true); CHECK(p.runtime.canOfferStop() && !p.home.canStop(40000));
    const SessionToken session{5,3}; const auto before=p.port.jobs.size();
    CHECK(p.runtime.queueStop(40000,"sample-network",p.home.context(),session));
    p.runtime.tick(40001,false,true); CHECK(p.port.jobs.size()==before && p.runtime.stopQueued());
    CHECK(!p.runtime.sessionReleased({5,4})); p.runtime.tick(40002,false,false); CHECK(p.port.jobs.size()==before);
    CHECK(p.runtime.sessionReleased(session)); p.runtime.tick(40003,false,false);
    CHECK(p.port.jobs.size()==before+1 && p.port.jobs.back().operation==ControlOperation::Status);
    p.port.result(true,HostPhase::Running); p.runtime.tick(40004,false,false);
    CHECK(p.port.jobs.back().operation==ControlOperation::Stop && !p.runtime.stopQueued() && p.home.lifecyclePending());
}
static void stop_confirmation_is_discarded_after_changed_context_or_failed_refresh() {
    for(bool changed:{false,true}) {
        Path p; p.home.network(true); p.runtime.tick(1,false,false);
        p.port.result(true,HostPhase::Running); p.runtime.tick(2,true,false);
        CHECK(p.runtime.queueStop(3,"sample-network",p.home.context()));
        if(changed) p.home.invalidate();
        p.runtime.tick(4,false,false); CHECK(p.port.jobs.back().operation==ControlOperation::Status);
        p.port.result(!changed?false:true,HostPhase::Running,changed?200:500); p.runtime.tick(5,true,false);
        CHECK(!p.runtime.stopQueued());
        for(const auto& job:p.port.jobs) CHECK(job.operation!=ControlOperation::Stop);
    }
}
static void diagnostics_publish_only_real_current_completions_and_submission_failures() {
    Path p;CHECK(!p.runtime.diagnostic().serial);p.home.network(true);p.runtime.tick(1,false,false);
    const auto old=p.port.jobs.back();p.port.result(false,HostPhase::Unknown,403);p.port.results.back().fault=ControlFault::ServiceForbidden;
    p.port.results.back().nativeError=-77;p.runtime.tick(2,true,false);
    const auto denied=p.runtime.diagnostic();CHECK(denied.serial==1 && denied.request==old.request && denied.context==old.context &&
        denied.operation==ControlOperation::Status && denied.fault==ControlFault::ServiceForbidden && denied.http==403 && denied.nativeError==-77);
    p.runtime.tick(3,true,false);CHECK(p.runtime.diagnostic().serial==1);
    p.runtime.retry(4);p.runtime.tick(4,false,false);p.home.invalidate();p.port.result(true,HostPhase::Running);p.runtime.tick(5,true,false);
    CHECK(p.runtime.diagnostic().serial==1);
    p.port.reject=true;p.runtime.tick(6,false,false);const auto rejected=p.runtime.diagnostic();
    CHECK(rejected.serial==2 && rejected.fault==ControlFault::SubmitFailed && rejected.context==p.home.context() && rejected.request && !rejected.http && !rejected.nativeError);
    p.port.reject=false;p.runtime.retry(7);p.runtime.tick(7,false,false);p.port.result(true,HostPhase::Running);p.runtime.tick(8,true,false);
    CHECK(p.runtime.diagnostic().serial==3 && p.runtime.diagnostic().fault==ControlFault::None && p.runtime.diagnostic().http==200);
}
static void rejected_automatic_submission_obeys_poll_cadence_and_explicit_retry() {
    Path p;p.home.network(true);p.port.reject=true;
    p.runtime.tick(100,false,false);CHECK(p.runtime.diagnostic().serial==1);
    for(unsigned now:{101u,1000u,15100u}){p.runtime.tick(now,false,false);CHECK(p.runtime.diagnostic().serial==1);}
    p.runtime.tick(15101,false,false);CHECK(p.runtime.diagnostic().serial==2);
    p.runtime.retry(15102);p.runtime.tick(15102,false,false);CHECK(p.runtime.diagnostic().serial==3);
    p.port.reject=false;p.runtime.retry(15103);p.runtime.tick(15103,false,false);CHECK(p.runtime.busy() && p.port.jobs.size()==1);
}
int main() {
    rejected_automatic_submission_obeys_poll_cadence_and_explicit_retry();
    diagnostics_publish_only_real_current_completions_and_submission_failures();
    verified_status_then_probe_keeps_explicit_entry_and_separate_facts();
    unavailable_github_does_not_prevent_an_independent_authenticated_desktop();
    paused_and_live_session_ownership_prevent_new_requests();
    lifecycle_acceptance_is_staged_and_never_becomes_readiness();
    stop_requires_fresh_state_and_confirmation_and_carries_observed_identity();
    stale_results_do_not_publish_or_release_a_newer_operation();
    rate_deadlines_survive_context_edits_manual_retry_and_clock_wrap();
    non_rate_403_and_lifecycle_expiry_trigger_only_verification();
    missing_identity_or_credentials_cannot_become_authenticated_checks();
    exponential_backoff_saturates_and_large_advice_remains_bounded();
    rejected_or_manual_probe_failure_requires_explicit_retry();
    confirmed_stop_waits_for_session_cleanup_and_a_new_status_verification();
    stop_confirmation_is_discarded_after_changed_context_or_failed_refresh();
    std::puts("Background control: 15 source-policy/identity/backoff/lifecycle/diagnostic scenarios passed.");
}
