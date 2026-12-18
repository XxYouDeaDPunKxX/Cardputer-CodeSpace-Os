#include "csos/text_copy.hpp"
#include "csos/local_navigation_view.hpp"
#include <cstdio>
#include <algorithm>
#include <cstring>
namespace csos {
std::array<MenuControl,5> menuControls(const MenuView& view) {
    if(view.identity.context.inSession || view.identity.page==MenuPage::Closed)return {};
    std::array<MenuControl,5> controls{};
    controls[0]={Key::Grave,275,2,37,24,""};
    if(view.identity.page==MenuPage::Light) {
        controls[1]={Key::Comma,8,165,25,24,""};controls[2]={Key::Slash,37,165,25,24,""};
    }else if(view.identity.page==MenuPage::Confirm) {
        controls[1]={Key::Grave,8,174,144,42,"Cancel"};
        controls[2]={Key::Enter,166,174,146,42,view.confirmation==LocalAction::StopCodespace?"Stop":"Disconnect"};
    }else {
        controls[1]={Key::Enter,236,2,30,24,""};controls[2]={Key::Semicolon,8,214,27,17,""};
        controls[3]={Key::Period,40,214,27,17,""};controls[4]={Key::Enter,222,211,90,24,"Open"};
    }
    return controls;
}
Key menuControlHit(const MenuView& view,int x,int y) {
    for(const auto& control:menuControls(view))if(control.contains(x,y))return control.key;
    return Key::None;
}
namespace {
const char* title(MenuPage page) {
    switch (page) {
    case MenuPage::Quick: return "Desktop controls";
    case MenuPage::Tools: return "Tools";
    case MenuPage::Access: return "Network and access";
    case MenuPage::Screens: return "Screens and controls";
    case MenuPage::Audio: return "Audio";
    case MenuPage::Codespace: return "Codespace";
    case MenuPage::Help: return "Help and status";
    case MenuPage::BleTest: return "BLE test";
    default: return "";
    }
}
}
MenuView menuView(const LocalNavigation& nav,const MenuContext& context) {
    MenuView out; out.identity=nav.snapshot(context); out.confirmation=nav.confirmation();
    if (nav.page()==MenuPage::Closed) return out;
    if(nav.page()==MenuPage::Light) {
        out.lightTarget=nav.lightTarget();
        copyText(out.title,out.lightTarget==LocalAction::TftBrightness?"TFT brightness":"Cardputer brightness");
        copyText(out.help,", ; -: less   / . +: more   `: back   Opt close");
        return out;
    }
    copyText(out.title,title(nav.page()));
    copyText(out.help,"Tab/; move  Enter select  ` back  Opt close");
    out.position=nav.selection(); out.total=nav.count();
    const unsigned first=std::min(out.position ? out.position-1 : 0,out.total>4 ? out.total-4 : 0);
    for(unsigned index=first;index<out.total && out.rowCount<4;++index) {
        const auto item=nav.item(index,context); auto& row=out.rows[out.rowCount++];
        copyText(row.label,item.label); row.selected=index==out.position; row.enabled=item.enabled;
        row.action=item.action;
        if (item.action==LocalAction::SetCapture) copyText(row.detail,context.captureWanted?"Requested":"Off");
        else if (item.action==LocalAction::SetPlayback) copyText(row.detail,context.playbackWanted?"Requested":"Off");
        if (row.selected && !item.enabled) {
            const bool lifecycle=item.action==LocalAction::StartCodespace || item.action==LocalAction::StopCodespace;
            copyText(out.notice,item.action==LocalAction::StartCodespace && context.inSession?
                "Unavailable during desktop session":lifecycle?"Check Codespace status first":"Connect the desktop to use this");
        }
        if (row.selected && nav.page()==MenuPage::Audio &&
            (item.action==LocalAction::Volume || item.action==LocalAction::MicGain || item.action==LocalAction::OutputGain))
            copyText(out.help,",: less  /: more  Enter: +1  Opt: close");
    }
    if(nav.page()==MenuPage::BleTest) {
        static constexpr const char* states[]{"Off","Starting","Controller on","Scanning (15 s)",
            "Stopping","Start failed; see USB log","Restart required; see USB log"};
        copyText(out.notice,states[static_cast<unsigned>(context.bleTrial.phase)]);
        if(context.bleTrial.phase==BleTrialPhase::On && context.bleTrial.scanCompleted)
            std::snprintf(out.notice,sizeof out.notice,"Scan finished: %lu reports",static_cast<unsigned long>(context.bleTrial.reports));
        // The small-display menu renders rows, not its general notice field.
        // This fourth row is feedback only; navigation still has three actions.
        auto& status=out.rows[out.rowCount++];
        static constexpr const char* labels[]{"Off","Starting","Controller on","Scanning (15 s)",
            "Stopping","Start failed","Restart required"};
        copyText(status.label,labels[static_cast<unsigned>(context.bleTrial.phase)]);
        status.enabled=true;
        if(context.bleTrial.phase==BleTrialPhase::On && context.bleTrial.scanCompleted)
            std::snprintf(status.label,sizeof status.label,"Scan done: %lu",static_cast<unsigned long>(context.bleTrial.reports));
        else if(context.bleTrial.phase==BleTrialPhase::Off && context.bleTrial.scanCompleted)
            std::snprintf(status.label,sizeof status.label,"Off; scan: %lu",static_cast<unsigned long>(context.bleTrial.reports));
    }
    if (nav.page()==MenuPage::Confirm) {
        const bool stop=nav.confirmation()==LocalAction::StopCodespace;
        copyText(out.title,stop?"Stop Codespace?":"Disconnect desktop?");
        copyText(out.notice,stop?"Stops Linux and ends its desktop session":"The Codespace will remain running");
        copyText(out.help,"Enter: confirm  `: back  Opt: close");
    }
    return out;
}
void applyAudioMenuStatus(MenuView& view,const AudioMenuStatus& audio) {
    for(unsigned i=0;i<view.rowCount;++i) {
        auto& row=view.rows[i];
        if(row.action==LocalAction::Volume)std::snprintf(row.detail,sizeof row.detail,"%u/10",unsigned(audio.volume));
        else if(row.action==LocalAction::MicGain || row.action==LocalAction::OutputGain)
            std::snprintf(row.detail,sizeof row.detail,"+%u dB",unsigned(row.action==LocalAction::MicGain?audio.micDb:audio.outputDb));
        else if(row.action==LocalAction::SetPlayback) {
            copyText(row.detail,view.identity.context.playbackWanted?"On":"Off");
            if(!audio.healthy || !audio.negotiated) {
                copyText(row.detail,!audio.healthy?"Not ready":"Waiting");
                if(row.selected && view.identity.context.inSession)
                    copyText(view.notice,!audio.healthy?"Audio not ready":"Waiting for Linux audio");
            }
        }else if(row.action==LocalAction::SetCapture) {
            copyText(row.detail,audio.captureActive?(audio.hostReady?"On Linux":"On waiting"):
                view.identity.context.captureWanted?"Starting":"Off");
            // Source code5 also covers queue/task refusal; a missing USB backend
            // is not evidence that RAM is low. Keep the existing code truthful.
            static constexpr const char* messages[]{"","Connect desktop","Audio error","MIC: data lost","Restart microphone",
                "Trace unavailable","MIC: Linux error","MIC: queue absent","Audio: driver error"};
            if(audio.error<9 && audio.error) {
                copyText(row.detail,messages[audio.error]);
                if(row.selected && view.identity.context.inSession)copyText(view.notice,messages[audio.error]);
            }
        }else if(row.action==LocalAction::SetMicrophoneTrace)
            copyText(row.detail,view.identity.context.traceWanted?"On":"Off");
    }
}
} // namespace csos
