#pragma once

#include "csos/home_view.hpp"
#include "csos/guide.hpp"
#include "csos/diagnostic_document.hpp"
#include "csos/calibration_setup.hpp"
#include "csos/wifi_setup_view.hpp"
#include "csos/local_navigation_view.hpp"
#include "csos/access_setup.hpp"
#include "csos/device_recovery.hpp"
#include "csos/operational_hud.hpp"
#include "csos/external_display.hpp"
#include <cstddef>

namespace csos {

// Single-owner rasterizer; caller owns transfer storage and its DMA lifetime.
class LocalRasterizer {
public:
    static constexpr unsigned MaxTftRows=ExternalDisplay::MaxRegionBytes/(ExternalDisplay::Width*2);
    LocalRasterizer();
    ~LocalRasterizer();
    static unsigned guideTextWidth(const char*,bool inSession);
    bool render(const DiagnosticDocumentView&,unsigned top,unsigned rows,std::uint8_t*,std::size_t capacity);
    bool renderHud(const DiagnosticDocumentView&,std::uint32_t elapsed,unsigned top,unsigned rows,std::uint16_t*,std::size_t capacity);
    bool render(const DeviceRecoveryView&,unsigned top,unsigned rows,std::uint8_t*,std::size_t capacity);
    bool renderHud(const DeviceRecoveryView&,std::uint32_t elapsed,unsigned top,unsigned rows,std::uint16_t*,std::size_t capacity);
    bool render(const GuideView&,unsigned top,unsigned rows,std::uint8_t*,std::size_t capacity);
    bool renderHud(const GuideView&,std::uint32_t elapsed,unsigned top,unsigned rows,std::uint16_t*,std::size_t capacity);
    LocalRasterizer(const LocalRasterizer&) = delete;
    LocalRasterizer& operator=(const LocalRasterizer&) = delete;
    // RGB565, high byte first. Invalid bounds/capacity leave output untouched.
    bool render(const HomeView&, unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity);
    bool render(const CalibrationView&,unsigned top,unsigned rows,std::uint8_t* wire,std::size_t capacity);
    bool render(const WifiSetupView&, unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity);
    // External TFT, pre-session only. Active-session controls use the HUD;
    // such a view is rejected without touching output storage.
    bool render(const MenuView&, unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity);
    bool render(const AccessView&, unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity);
    // Cardputer HUD session controls, content rows0..112 only. Native numeric
    // RGB565 pixels; capacity is measured in pixels, not bytes. elapsed is
    // selected-row age and must stay fixed while one frame is rasterized.
    bool renderHud(const MenuView&, std::uint32_t elapsed, unsigned top, unsigned rows,
                   std::uint16_t* pixels, std::size_t capacity);
    bool renderHud(const WifiSetupView&, std::uint32_t elapsed, unsigned top, unsigned rows,
                   std::uint16_t* pixels, std::size_t capacity);
    bool renderHud(const AccessView&, std::uint32_t elapsed, unsigned top, unsigned rows,
                   std::uint16_t* pixels, std::size_t capacity);
    bool renderHud(const OperationalHudView&,std::uint32_t elapsed,unsigned top,unsigned rows,
                   std::uint16_t* pixels,std::size_t capacity);
    // Disjoint status tail, absolute rows113..134; same numeric RGB565 storage.
    bool renderHudStatusDifference(const HudStatusView& prior,const HudStatusView& next,unsigned top,unsigned rows,
        std::uint16_t* pixels,std::size_t capacity,bool& changed) {
        if(!renderHudStatus(prior,top,rows,pixels,capacity))return false;
        comparing_=true;different_=false;
        const bool ok=renderHudStatus(next,top,rows,pixels,capacity);
        comparing_=false;changed=different_;return ok;
    }
    bool renderHudStatus(const HudStatusView&,unsigned top,unsigned rows,std::uint16_t* pixels,std::size_t capacity);
    bool renderHud(const HomeView&,std::uint32_t,unsigned top,unsigned rows,std::uint16_t*,std::size_t capacity);
    // Reuse the fenced caller strip to compare exact old/new pixels, without a
    // full-screen framebuffer, hashes or another DMA allocation.
    template<class T> bool renderDifference(const T& next,const T& prior,unsigned top,unsigned rows,
                                            std::uint8_t* wire,std::size_t capacity,bool& changed) {
        if(!render(prior,top,rows,wire,capacity))return false;
        comparing_=true;different_=false;
        const bool ok=render(next,top,rows,wire,capacity);
        comparing_=false;changed=different_;return ok;
    }
    template<class T> bool renderHudDifference(const T& next,const T& prior,std::uint32_t age,std::uint32_t priorAge,
                                               unsigned top,unsigned rows,std::uint16_t* pixels,std::size_t capacity,bool& changed) {
        if(!renderHud(prior,priorAge,top,rows,pixels,capacity))return false;
        comparing_=true;different_=false;
        const bool ok=renderHud(next,age,top,rows,pixels,capacity);
        comparing_=false;changed=different_;return ok;
    }
private:
    bool prepareCanvas();
    bool prepare(unsigned top, unsigned rows, std::uint8_t* wire, std::size_t capacity);
    void pack(unsigned rows, std::uint8_t* wire);
    void packHud(unsigned rows,std::uint16_t* pixels);
    bool comparing_=false,different_=false;
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace csos
