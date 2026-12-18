#include "csos/guide.hpp"
#include "csos/text_wrap.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
std::array<MenuControl,5> guideControls(const GuideView& view) {
    if(!view.revision || view.inSession)return {};
    return {{{Key::Semicolon,8,218,22,17,""},{Key::Period,34,218,22,17,""},
        {Key::Comma,135,218,22,17,""},{Key::Slash,161,218,22,17,""},{Key::Grave,273,218,36,17,""}}};
}
Key guideControlHit(const GuideView& view,int x,int y) {
    for(const auto& control:guideControls(view))if(control.contains(x,y))return control.key;
    return Key::None;
}
const GuideTopic* guideTopic(unsigned index) {
    static constexpr GuideTopic topics[]={
        {"Reading the guide",{{
            {"Up / Down","Change topic."},
            {"Enter / Right","Read the next part of the same topic."},
            {"Left","Read the previous part."},
            {"Esc / Opt","Esc returns to Help. Opt closes local settings."},
            {"Two screens","Before Linux, read on the TFT. During Linux, read on the Cardputer HUD. Local menu keys do not type into Linux."}
        }}},
        {"Startup and session",{{
            {"Connect desktop","Known Wi-Fi can reconnect and checks run automatically. Connect explicitly when the desktop is ready."},
            {"Cancel","During connection, use Esc, Opt or the visible Cancel action. Wait for the connection owner to finish closing."},
            {"Start Codespace","Start is available only after GitHub confirms the machine is stopped. Unknown status does not mean stopped."},
            {"R: check status","Check again without starting. After an uncertain lifecycle request, status verification resumes after 30 seconds when the current request finishes."},
            {"Choose / activate","Direction keys or Tab choose a Home action. Enter activates it. A calibrated stylus can select visible controls."}
        }}},
        {"Wi-Fi networks",{{
            {"Wi-Fi networks","Scan, select the detected network and enter its password. R scans again."},
            {"Saved profiles","Up to eight networks support automatic recovery. A new profile is saved only after a successful connection test."},
            {"Manual name","The same list includes Enter network name and Forget a saved network."},
            {"During Linux","A confirmed network change is queued for after you leave the current desktop session."}
        }}},
        {"Separate access roles",{{
            {"Wi-Fi","The password for your wireless network."},
            {"GitHub access","The Codespace name and GitHub token manage the machine."},
            {"Service / desktop","The service username and password authenticate the WSS bridge. The desktop PIN authenticates the paired desktop."},
            {"Editors","Values stay visible, including passwords and access codes. Enter accepts. Opt cancels. Type with the physical keyboard."},
            {"Confirm and save","Check the save result. An open session keeps the access values with which it connected."}
        }}},
        {"Keys and modifiers",{{
            {"Opt: tap / hold","A short tap changes Type / Control. Hold for one second to open settings. The change releases held input and drag, preserving zoom and pan."},
            {"Type / Fn","Type sends keys to Linux. Tap Fn to turn its layer on or off."},
            {"Aa: tap","An isolated tap under 350 ms toggles Shift lock and the blue symbols printed on the keyboard."},
            {"Aa: hold","Hold for Shift. Using another input while held preserves the previous lock. In Control, Aa toggles pointer precision."},
            {"Ctrl / Alt","Tap to prepare the next key or pointer action; tap again to cancel. Hold to keep the modifier pressed."},
            {"Operational key maps","Fn, Ctrl, Alt, Super and Aa/Shift maps show examples. Results depend on the active application and XFCE settings. CS OS sends the keys."}
        }}},
        {"Fn and Linux",{{
            {"Fn + numbers","In Type: 1 to 9 send F1 to F9; 0 sends F10; minus sends F11; equals sends F12."},
            {"Fn + navigation","Direction keys send arrows. Brackets send Page Up / Page Down. H: Home. E: End. I: Insert."},
            {"Other Fn keys","P: Print Screen. M: Menu. Del: Delete. Esc: Escape. With Fn off, the Esc key types a grave accent."},
            {"Fn + Tab: Super","Tap to prepare Super; tap again to cancel. Hold to keep Super pressed."},
            {"After Super","Fn stays on. Turn it off to type normally; a prepared Super modifier remains available."}
        }}},
        {"Pointer",{{
            {"Directions / Aa","In Control, direction keys move the pointer without Fn. Aa toggles precision."},
            {"Enter: click","Release for a left click. Hold at least 0.6 seconds for a right click on release."},
            {"Space: drag","Toggle a held left button. Esc releases it without changing Linux tabs."},
            {"During drag","Stylus input and Enter clicks are suspended."},
            {"Other buttons","Quote: middle button. Backslash: held right button. Brackets: wheel. Change to Type to enter text."}
        }}},
        {"View",{{
            {"E A S D: view","In Control, move only the viewport. Direction keys move the pointer."},
            {"Outside the view","The viewport stays still until the pointer returns; edge tracking can then resume."},
            {"Zoom / view mode","Minus and equals adjust zoom. Tab switches whole and native views. Brackets control the wheel."},
            {"F: move window","Only in Control, direction keys move the window. Enter accepts; Esc cancels."},
            {"Drag and stylus","During drag, E A S D does not pan and direction keys drag. Calibrated stylus input works in both view modes."}
        }}},
        {"Stylus",{{
            {"Tap / hold","Tap for a left click. Hold still for at least 0.6 seconds for a right click at the initial point."},
            {"Absolute position","Touch acts at the selected point, not as a trackpad. Use a stylus for the edges. Calibrate touch before Linux. Without a valid map, Connect offers calibration once per boot; you can continue with the keyboard."},
            {"Dragging","Change to Control and use Space."},
            {"Modifiers","Prepared Ctrl, Alt and Super apply to clicks, stylus and drag. Aa retains its state for the current input mode."},
            {"Suspended touch","No remote touch in local menus, during drag or window movement, or while the TFT is dark. Before Linux, visible local controls use calibrated taps."}
        }}},
        {"Options and image",{{
            {"Opt / menus","Hold Opt to open settings; tap to close them. Up / Down chooses, Enter opens, Esc returns."},
            {"During Linux","Local settings stay on the Cardputer HUD. The desktop stays on the TFT."},
            {"Screens and controls","Adjust light, FPS limit, video quality, cursor, monitor and image refresh."},
            {"Server / Maximum FPS","Server follows the host limit. Maximum removes the device's chosen limit; it does not promise a particular frame rate."},
            {"Codespace / audio","Codespace controls include a Super tap or Super for the next key. Playback and microphone are separate, with volume and gains."}
        }}},
        {"Lights and saved settings",{{
            {"Adjust a light","Under Screens and controls, open TFT brightness or Cardputer brightness. Left / Right adjusts in 10% steps. Esc returns. Range: 10% to 100%."},
            {"Saving","Light, quality and FPS preferences save automatically. A save error means the new value is not confirmed for the next boot."},
            {"TFT light on/off","Darken the TFT without closing Linux. Available only during a session; Cardputer controls remain visible."},
            {"Restore TFT light","Hold Opt, open Screens and controls and toggle TFT light on/off. Changing TFT brightness also restores its light. Darkening is temporary."}
        }}},
        {"Diagnosis and recovery",{{
            {"Information","Network, GitHub and desktop states are distinct. CPU and memory measurements describe the Cardputer, not the Codespace."},
            {"Events","Recorded faults are listed newest first."},
            {"Check connection","Check status without starting. A WSS 404 response does not prove that the Codespace is stopped."},
            {"Uncertain start / stop","After 30 seconds of uncertainty, GitHub verification resumes when the current request finishes. R checks again without resending start or stop."},
            {"API limits / access","API limits remain enforced. For 401 or 403, inspect the access role and cause; the status code alone does not establish the origin."},
            {"Session lost","Return to Home, check status and explicitly Connect desktop when ready."}
        }}},
        {"Closing Linux",{{
            {"Disconnect","Close the Cardputer desktop session and leave Linux running."},
            {"Stop Codespace","Requires confirmation and stops the machine and its processes. Switching off the Cardputer does not immediately stop the Codespace."},
            {"Presence","Authenticated presence maintains host activity within GitHub limits."},
            {"Stop / start","Retains files, settings and installed applications, not running windows or processes. A rebuild restores the project's managed Linux baseline and persistent desktop data."},
            {"Storage and quota","Storage consumes quota even while stopped. Reaching a quota does not itself mean that files were deleted. Deleting a Codespace is distinct from stopping it."}
        }}}
    };
    static_assert(sizeof topics/sizeof *topics==13);
    return index<13?&topics[index]:nullptr;
}
bool Guide::page(unsigned topic,unsigned part,bool small) {
    const auto* content=guideTopic(topic);
    if(!measure_ || !content || measure_("W",small)==0)return false;
    const unsigned rows=small?2:4;unsigned total=0;std::array<unsigned,8> counts{};
    for(unsigned i=0;i<content->items.size() && content->items[i].command;++i) {
        unsigned lines=0;
        if(!wrapText(content->items[i].text,small,small?194:292,measure_,[&](const char*){return ++lines<=256;}))return false;
        counts[i]=(lines+rows-1)/rows;total+=counts[i];
    }
    if(!total || total>=128)return false;
    part%=total;unsigned item=0,local=part;
    while(item<counts.size() && local>=counts[item]){local-=counts[item];++item;}
    if(item>=counts.size() || std::strlen(content->title)>=sizeof view_.title ||
       std::strlen(content->items[item].command)>=sizeof view_.command)return false;
    GuideView result;result.topic=topic;result.part=part;result.parts=total;result.inSession=small;
    std::strcpy(result.title,content->title);std::strcpy(result.command,content->items[item].command);
    unsigned line=0;
    if(!wrapText(content->items[item].text,small,small?194:292,measure_,[&](const char* text) {
        if(line>=local*rows && result.rows<rows)std::strcpy(result.lines[result.rows++],text);
        ++line;return true;
    }))return false;
    if(++sequence_==0)++sequence_;
    result.revision=sequence_;view_=result;return true;
}
bool Guide::open(bool small) {return page(0,0,small);}
bool Guide::accept(const LocalKey& key,const GuideView& shown) {
    if(!view_.revision || key.event.edge!=KeyEdge::Down || key.control || key.alt ||
       shown.revision!=view_.revision || shown.topic!=view_.topic || shown.part!=view_.part || shown.inSession!=view_.inSession)return false;
    const auto code=key.event.key;
    if(code==Key::Semicolon || code==Key::Period || code==Key::Tab)
        return page((view_.topic+(code==Key::Semicolon?12:1))%13,0,view_.inSession);
    if(code==Key::Comma || code==Key::Slash || code==Key::Enter)
        return page((view_.topic),(view_.part+(code==Key::Comma?view_.parts-1:1))%view_.parts,view_.inSession);
    return false;
}
} // namespace csos
