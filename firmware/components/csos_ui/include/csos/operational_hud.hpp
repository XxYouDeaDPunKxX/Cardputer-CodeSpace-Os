#pragma once
#include "csos/remote_input.hpp"
#include <array>
namespace csos {
// Copies of existing operational HUD facts, not another input/mode owner.
struct OperationalHudView {
    RemoteInputSnapshot input{};
    std::uint16_t zoomPercent=0;
    bool blank=false;
};
// One visible input identity for scheduling and presenter equality. Ordinary
// text input that leaves these facts unchanged needs no HUD body repaint.
inline std::array<int,8> hudInputIdentity(const RemoteInputSnapshot& v) {
    return {static_cast<int>(v.mode),v.fn,v.uppercase,v.precise,v.window,v.drag,v.pending,v.held};
}
struct HudStatusView {
    RemoteInputSnapshot input{};
    bool editor=false,online=false,ready=false,microphoneActive=false;
    std::int16_t rssi=-128,batteryPercent=-1,cpuPercent=-1;
    std::uint16_t fps=0;
};
// Exact visible identity; irrelevant input fields and RSSI changes within a bar
// do not trigger another raster pass. Matches renderHudStatus's facts.
inline std::array<int,8> hudStatusIdentity(const HudStatusView& v) {
    const bool aa=v.editor?v.input.uppercase:v.input.mode==RemoteMode::Type?
        v.input.uppercase || (v.input.held&4):v.input.precise;
    return {v.input.fn,aa,!v.online?0:v.rssi>-60?3:v.rssi>-75?2:1,
        v.batteryPercent,v.cpuPercent,v.microphoneActive,v.ready,
        v.microphoneActive || !v.ready?0:int(v.fps)};
}
} // namespace csos
