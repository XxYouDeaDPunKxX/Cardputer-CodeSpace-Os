#pragma once
#include "csos/local_navigation.hpp"
#include "csos/device_settings.hpp"
#include "csos/text_copy.hpp"
#include <array>
#include <cstdio>
#include <cstring>

namespace csos {
struct MenuViewRow {
    char label[33]{}, detail[20]{};
    bool selected = false, enabled = false;
    LocalAction action = LocalAction::None;
};
struct MenuView {
    MenuSnapshot identity{};
    LocalAction confirmation = LocalAction::None;
    char title[28]{}, notice[65]{}, help[48]{};
    MenuViewRow rows[4]{};
    unsigned rowCount = 0, position = 0, total = 0;
    bool saveFailed = false;
    bool lightFailed = false;
    LocalAction lightTarget = LocalAction::None;
    std::uint8_t brightnessPercent = 0;
};
MenuView menuView(const LocalNavigation&,const MenuContext&);
struct AudioMenuStatus {
    bool healthy=false,negotiated=false,captureActive=false,hostReady=false;
    std::uint8_t volume=5,micDb=0,outputDb=10,error=0;
};
struct DeviceMenuStatus {
    DeviceSettings settings;
    bool saveFailed=false, lightFailed=false, externalDark=false;
    bool frameReady=false, cursor=true;
};
// Keep this pure composition visible so constrained callers can reuse view storage.
inline void applyDeviceMenuStatus(MenuView& view, const DeviceMenuStatus& status) {
    view.saveFailed = status.saveFailed;
    view.lightFailed = status.lightFailed;
    const auto& settings = status.settings;
    if (view.identity.page == MenuPage::Light) {
        view.brightnessPercent = 10 * (view.lightTarget == LocalAction::TftBrightness
            ? settings.tftBrightness : settings.hudBrightness);
    }
    for (auto& row : view.rows) {
        if (row.action == LocalAction::TftBrightness || row.action == LocalAction::HudBrightness) {
            std::memset(row.detail, 0, sizeof row.detail);
            std::snprintf(row.detail, sizeof row.detail, "%u%%", 10u * unsigned(
                row.action == LocalAction::TftBrightness ? settings.tftBrightness : settings.hudBrightness));
        } else if (row.action == LocalAction::BlankTft) {
            copyText(row.detail, status.externalDark ? "Off" : "On");
        } else if (row.action == LocalAction::Quality) {
            copyText(row.detail, deviceQualityName(settings.quality));
        } else if (row.action == LocalAction::Fps) {
            copyText(row.detail, deviceFpsName(settings.fpsCap));
        } else if (row.action == LocalAction::Cursor) {
            copyText(row.detail, status.frameReady ? (status.cursor ? "On" : "Off") : "Unknown");
        }
    }
}
// Presentation owns audio labels/status copy; native orchestration supplies facts.
void applyAudioMenuStatus(MenuView&,const AudioMenuStatus&);
struct MenuControl {
    Key key=Key::None;
    int x=0,y=0,width=0,height=0;
    const char* label="";
    bool contains(int px,int py) const {return key!=Key::None && px>=x && px<x+width && py>=y && py<y+height;}
};
// The same bounded control list defines visible faces and local touch targets.
std::array<MenuControl,5> menuControls(const MenuView&);
Key menuControlHit(const MenuView&,int x,int y);
} // namespace csos
