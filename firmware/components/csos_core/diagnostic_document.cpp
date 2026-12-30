#include "csos/diagnostic_document.hpp"
#include "csos/text_wrap.hpp"
#include "csos/control_runtime.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace csos {
std::array<MenuControl,4> diagnosticControls(const DiagnosticDocumentView& view) {
    if(!view.revision || view.inSession)return {};
    return {{{Key::Semicolon,8,214,27,17,""},{Key::Period,40,214,27,17,""},
        {view.kind==DiagnosticDocumentKind::Diagnostics?Key::Enter:Key::None,236,2,30,24,""},{Key::Grave,275,2,37,24,""}}};
}
Key diagnosticControlHit(const DiagnosticDocumentView& view,int x,int y) {
    for(const auto& control:diagnosticControls(view))if(control.contains(x,y))return control.key;
    return Key::None;
}
namespace {
const char* controlCause(ControlFault fault) {
    switch(fault) {
    case ControlFault::ServiceUnauthorized:return "Service access unauthorized";
    case ControlFault::ServiceForbidden:return "Service access forbidden";
    case ControlFault::DesktopPinRejected:return "Desktop PIN rejected";
    case ControlFault::Tls:return "TLS verification failed";
    case ControlFault::Clock:return "Clock synchronization failed";
    case ControlFault::TransportTimeout:return "Transport timed out";
    case ControlFault::Transport:return "Transport failed";
    case ControlFault::Protocol:return "Protocol error";
    case ControlFault::DesktopUnavailable:return "Linux desktop unavailable";
    case ControlFault::Cleanup:return "Transport cleanup unverified";
    case ControlFault::NoMemory:return "Not enough transport memory";
    case ControlFault::LifecycleTimeout:return "Lifecycle result unverified";
    default:return nullptr;
    }
}
bool samePage(const DiagnosticDocumentView& a,const DiagnosticDocumentView& b) {
    if(a.kind!=b.kind || a.page!=b.page || a.pages!=b.pages || a.rows!=b.rows ||
       a.inSession!=b.inSession || a.logRevision!=b.logRevision || std::strcmp(a.title,b.title))return false;
    for(unsigned n=0;n<4;++n)if(std::strcmp(a.lines[n],b.lines[n]))return false;
    return true;
}
template<class Emit> bool sections(DiagnosticDocumentKind kind,bool small,const DiagnosticFacts& f,
                                   const DiagnosticSnapshot& log,char (&text)[4][96],Emit emit) {
    auto& a=text[0];auto& b=text[1];auto& c=text[2];auto& d=text[3];
    a[0]=b[0]=c[0]=d[0]=0;
    if(kind==DiagnosticDocumentKind::DeviceInfo)
        return emit("Device information",{"Device: Cardputer ADV","TFT: 320 x 240","HUD: 240 x 135",
            f.calibrationValid?"Stylus: calibrated (9+8)":"Stylus: not calibrated"});
    if(kind==DiagnosticDocumentKind::Events) {
        if(!log.count)return emit("Recent events",{"No fault recorded"});
        for(unsigned n=0;n<log.count && n<log.events.size();++n) {
            const auto& event=log.events[n];const auto sec=event.atMs/1000;
            std::snprintf(a,sizeof a,"+%u:%02u  %s",unsigned(sec/60),unsigned(sec%60),diagnosticAreaText(event.area));
            const bool session=event.area==DiagnosticArea::Session;
            const char* cause=session?diagnosticExitText(static_cast<DiagnosticExit>(event.code)):
                diagnosticFaultText(static_cast<DiagnosticFault>(event.code));
            c[0]=d[0]=0;
            if(event.area==DiagnosticArea::Cloud) {
                const auto* specific=controlCause(static_cast<ControlFault>(event.detail));
                if(specific)cause=specific;
                if(event.http>=100 && event.http<=599)std::snprintf(c,sizeof c,"HTTP: %d",event.http);
                if(event.nativeError)std::snprintf(d,sizeof d,"Native error: %ld",long(event.nativeError));
            }
            std::snprintf(b,sizeof b,"%s [%ld]",cause,long(session?event.code:event.detail));
            if(event.code==static_cast<unsigned>(DiagnosticFault::CloudRequest) && event.http>=100 && event.http<=599 &&
               static_cast<ControlFault>(event.detail)==ControlFault::OperationFailed)
                std::snprintf(b,sizeof b,"GitHub HTTP %d [%ld]",event.http,long(event.detail));
            if(!emit("Recent events",{a,b,c,d}))return false;
        }
        return true;
    }
    std::snprintf(a,sizeof a,"Wi-Fi: %s",f.home.online?"connected":"disconnected");
    if(small) {
        if(!emit("Connection",{a,f.frameReady?"Desktop: ready":"Desktop: waiting for image"}))return false;
    }else {
        std::snprintf(b,sizeof b,"Codespace: %s",homeText(homeHostText(f.home)));
        std::snprintf(c,sizeof c,"Desktop: %s",homeText(homeDesktopText(f.home)));
        if(!emit("Connection",{a,b,c}))return false;
    }
    const auto& device=f.device;
    std::strcpy(a,"Battery: --");std::strcpy(b,"Local CPU: --");std::strcpy(c,"Free heap: --");std::strcpy(d,"Chip: --");
    if(f.batteryPercent>=0 && f.batteryPercent<=100)std::snprintf(a,sizeof a,"Battery: %d%%",f.batteryPercent);
    if(device.available) {
        if(device.cpuPercent>=0 && device.cpuPercent<=100)std::snprintf(b,sizeof b,"Local CPU: %d%%",device.cpuPercent);
        std::snprintf(c,sizeof c,"Free heap: %lu KiB",static_cast<unsigned long>(device.freeInternalBytes/1024));
    }
    if(device.chipTemperatureValid && std::isfinite(device.chipCelsius))std::snprintf(d,sizeof d,"Chip: %.1f C",double(device.chipCelsius));
    if(!emit("Cardputer",{a,b,c,d}))return false;
    if(device.detailedAvailable) {
        std::snprintf(a,sizeof a,"Minimum: %lu KiB",static_cast<unsigned long>(device.minimumInternalBytes/1024));
        std::snprintf(b,sizeof b,"Largest block: %lu KiB",static_cast<unsigned long>(device.largestInternalBytes/1024));
        if(!emit("Memory",{a,b}))return false;
    }
    if(f.home.online) {
        std::strcpy(a,"Signal: --");
        if(f.rssi!=-128)std::snprintf(a,sizeof a,"Signal: %d dBm",f.rssi);
        std::snprintf(b,sizeof b,"Channel: %u",f.channel);
        const auto ip=f.address;
        std::snprintf(c,sizeof c,"IP: %u.%u.%u.%u",unsigned(ip&255),unsigned((ip>>8)&255),unsigned((ip>>16)&255),unsigned(ip>>24));
        // Preserve the source's optional verified channel/address observations.
        if(!emit("Wi-Fi",{a,f.channel?b:"",ip?c:""}))return false;
    }
    if(small && f.videoSample) {
        std::strcpy(a,"FPS: --");std::strcpy(b,"Received: --");
        if(std::isfinite(f.fps) && f.fps>=0)std::snprintf(a,sizeof a,"%.1f FPS",double(f.fps));
        if(std::isfinite(f.receivedKiBs) && f.receivedKiBs>=0)std::snprintf(b,sizeof b,"%.0f KiB/s received",double(f.receivedKiBs));
        if(!emit("Video",{a,b}))return false;
    }
    if(device.detailedAvailable) {
        std::snprintf(a,sizeof a,"Uptime: %llu min",static_cast<unsigned long long>(device.detailedUs/60000000));
        std::snprintf(b,sizeof b,"Reset code: %d",device.resetReason);
        if(!emit("Boot",{a,b}))return false;
    }
    return true;
}
}
bool DiagnosticDocument::page(DiagnosticDocumentKind kind,unsigned requested,bool small) {
    if(!measure_ || !measure_("W",small) || kind>DiagnosticDocumentKind::DeviceInfo)return false;
    // A changed section count can wrap the requested page. Repeat once in this
    // frame instead of recursively nesting another formatting/navigation stack.
    for(unsigned pass=0;pass<2;++pass) {
    auto& result=working_;result={};result.kind=kind;result.inSession=small;result.page=requested;
    result.logRevision=kind==DiagnosticDocumentKind::Events?log_.revision:0;
    const unsigned rows=small?3:4;unsigned total=0;
    const bool valid=sections(kind,small,facts_,log_,text_,[&](const char* title,std::initializer_list<const char*> facts) {
        unsigned line=0;
        for(const auto* fact:facts)if(!wrapText(fact,small,small?194:268,measure_,[&](const char* text) {
            if(total+line/rows==requested) {
                std::strcpy(result.title,title);std::strcpy(result.lines[result.rows++],text);
            }
            return ++line<=256;
        }))return false;
        total+=(line+rows-1)/rows;return total<128;
    });
    if(!valid || !total)return false;
    if(requested>=total){requested%=total;continue;}
    result.pages=total;
    // Live measurements change the pixels, not the identity of this page's
    // controls. A different page, layout or document lifetime gets a new token.
    if(!view_.revision || view_.kind!=kind || view_.page!=requested || view_.pages!=total || view_.inSession!=small) {
        if(++controlSequence_==0)++controlSequence_;
        result.controls=controlSequence_;
    }else result.controls=view_.controls;
    if(!view_.revision || !samePage(view_,result)) {
        if(++sequence_==0)++sequence_;
        result.revision=sequence_;view_=result;
    }
    return true;
    }
    return false;
}
bool DiagnosticDocument::open(DiagnosticDocumentKind kind,bool small) {
    if(!measure_ || !measure_("W",small) || kind>DiagnosticDocumentKind::DeviceInfo)return false;
    close();return page(kind,0,small);
}
void DiagnosticDocument::update(const DiagnosticFacts& facts,const DiagnosticSnapshot& log) {
    facts_=facts;log_=log;
    if(view_.revision)page(view_.kind,view_.page,view_.inSession);
}
bool DiagnosticDocument::controlsCurrent(const DiagnosticDocumentView& shown) const {
    return view_.revision && shown.revision && shown.controls && shown.controls==view_.controls &&
        shown.kind==view_.kind && shown.page==view_.page && shown.pages==view_.pages && shown.inSession==view_.inSession;
}
bool DiagnosticDocument::accept(const LocalKey& key,const DiagnosticDocumentView& shown) {
    if(!controlsCurrent(shown) || key.event.edge!=KeyEdge::Down || key.control || key.alt)return false;
    const auto code=key.event.key;
    const bool previous=code==Key::Semicolon || code==Key::Comma;
    if(previous || code==Key::Period || code==Key::Slash || code==Key::Tab)
        return page(view_.kind,(view_.page+(previous?view_.pages-1:1))%view_.pages,view_.inSession);
    return false;
}
} // namespace csos
