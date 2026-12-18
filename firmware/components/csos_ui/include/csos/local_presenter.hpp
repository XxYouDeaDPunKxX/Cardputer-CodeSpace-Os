#pragma once
#include "csos/external_display.hpp"
#include "csos/local_renderer.hpp"
#include <variant>

namespace csos {
// Single application-task owner. Keep the caller's DMA-capable strip alive
// even after a timeout/fault: an outstanding transfer can still retain it.
// Initialize the display first; suspend preceding producers before handing
// presentation over. The presenter fences any preceding DMA before rendering.
class LocalPresenter {
public:
    LocalPresenter(ExternalDisplay& display, LocalRasterizer& rasterizer,std::uint8_t* wire, std::size_t capacity)
        : display_(display), rasterizer_(rasterizer),wire_(wire), capacity_(capacity) {}
    LocalPresenter(const LocalPresenter&) = delete;
    LocalPresenter& operator=(const LocalPresenter&) = delete;
    std::uint32_t queue(const HomeView&);
    std::uint32_t queue(const CalibrationView&);
    std::uint32_t queue(const GuideView&);
    std::uint32_t queue(const DiagnosticDocumentView&);
    std::uint32_t queue(const DeviceRecoveryView&);
    std::uint32_t queue(const WifiSetupView&);
    std::uint32_t queue(const MenuView&);
    std::uint32_t queue(const AccessView&);
    DisplayResult tick(std::uint32_t now);
    // Drop unsent local work and fence retained pixels before desktop ownership.
    // Busy/fault never releases caller storage. Cleanup remains callable after
    // a timeout; a prior fatal fault still prevents resume/new presentation.
    DisplayResult suspend();
    bool resume();
    std::uint32_t presentedRevision() const { return presented_.revision; }
    const HomeView* presentedHome() const;
    const CalibrationView* presentedCalibration() const;
    const GuideView* presentedGuide() const;
    const DiagnosticDocumentView* presentedDiagnostic() const;
    const DeviceRecoveryView* presentedDeviceRecovery() const;
    const WifiSetupView* presentedSetup() const;
    const MenuView* presentedMenu() const;
    const AccessView* presentedAccess() const;
private:
    using View = std::variant<std::monostate,HomeView,WifiSetupView,MenuView,AccessView,CalibrationView,GuideView,DeviceRecoveryView,DiagnosticDocumentView>;
    struct Frame {
        View view{};
        std::uint32_t revision = 0;
    } queued_, active_, presented_;
    template<class T> std::uint32_t queueView(const T& view) {
        if (failed_ || suspended_ || !validStorage()) return 0;
        queued_.view = view;
        return queued_.revision = nextRevision();
    }
    std::uint32_t nextRevision();
    bool validStorage() const { return wire_ && capacity_ >= 320 * 6 * 2; }
    ExternalDisplay& display_;
    LocalRasterizer& rasterizer_;
    std::uint8_t* wire_;
    std::size_t capacity_;
    std::uint32_t sequence_ = 0, submittedAt_ = 0;
    unsigned row_ = 0;
    bool pending_ = false, failed_ = false, suspended_ = false;
};
// The sink must consume/copy all numeric RGB565 pixels before returning. One
// app-task owner shares the rasterizer with the pre-session TFT presenter.
using HudWrite = bool (*)(unsigned top,unsigned rows,const std::uint16_t* pixels,std::size_t count);
class HudPresenter {
public:
    HudPresenter(LocalRasterizer& rasterizer,HudWrite write,std::uint16_t* pixels,std::size_t capacity)
        : rasterizer_(rasterizer),write_(write),pixels_(pixels),capacity_(capacity) {}
    std::uint32_t queue(const MenuView&,std::uint32_t selectedAge);
    std::uint32_t queue(const WifiSetupView&,std::uint32_t selectedAge);
    std::uint32_t queue(const AccessView&,std::uint32_t selectedAge);
    std::uint32_t queue(const GuideView&,std::uint32_t selectedAge);
    std::uint32_t queue(const DiagnosticDocumentView&,std::uint32_t selectedAge);
    std::uint32_t queue(const DeviceRecoveryView&,std::uint32_t selectedAge);
    std::uint32_t queue(const OperationalHudView&,std::uint32_t selectedAge=0);
    std::uint32_t queue(const HomeView& view,std::uint32_t age=0) {return queueView(view,age);}
    DisplayResult tick();
    void invalidatePixels() {
        resident_=false;activeRevision_=presentedRevision_=0;row_=0;
        active_=std::monostate{};presented_=std::monostate{};
    }
    const MenuView* presented() const { return std::get_if<MenuView>(&presented_); }
    const WifiSetupView* presentedSetup() const { return std::get_if<WifiSetupView>(&presented_); }
    const AccessView* presentedAccess() const { return std::get_if<AccessView>(&presented_); }
    const GuideView* presentedGuide() const { return std::get_if<GuideView>(&presented_); }
    const DiagnosticDocumentView* presentedDiagnostic() const {return std::get_if<DiagnosticDocumentView>(&presented_);}
    const DeviceRecoveryView* presentedDeviceRecovery() const { return std::get_if<DeviceRecoveryView>(&presented_); }
    std::uint32_t presentedRevision() const { return presentedRevision_; }
private:
    LocalRasterizer& rasterizer_;
    HudWrite write_;
    std::uint16_t* pixels_;
    std::size_t capacity_;
    using View=std::variant<std::monostate,MenuView,WifiSetupView,AccessView,OperationalHudView,GuideView,DeviceRecoveryView,DiagnosticDocumentView,HomeView>;
    View queued_{},active_{},presented_{};
    template<class T> std::uint32_t queueView(const T& view,std::uint32_t age) {
        if(failed_ || !write_ || !pixels_ || capacity_<240*6) return 0;
        if(++sequence_==0) ++sequence_;
        queued_=view; queuedAge_=age;
        return queuedRevision_=sequence_;
    }
    std::uint32_t sequence_=0,queuedRevision_=0,activeRevision_=0,presentedRevision_=0;
    std::uint32_t queuedAge_=0,activeAge_=0;
    std::uint32_t presentedAge_=0;
    unsigned row_=0;
    bool failed_=false,resident_=false;
};
} // namespace csos
