#pragma once
#include "csos/desktop_presentation.hpp"
#include "csos/desktop_frame.hpp"
#include "csos/desktop_inbox.hpp"
#include <memory>
namespace csos {
// Single presentation-task owner. Public step permits deterministic native
// lifecycle/delay tests with the same decoder, leases and display fences.
// Calls are not thread safe: only the mailbox below crosses task boundaries.
class DesktopPresentationOwner final : private DesktopFramePort {
public:
    bool begin(const PresentationJob&);
    void configure(PresentationOptions value) { options_=value; }
    void stop() { stopping_=true; }
    void step(std::uint32_t now);
    // Presentation task only: acquisition is refused while DMA is pending.
    void sampleTouch(std::uint32_t now);
    PresentationSnapshot snapshot() const { return state_; }
private:
    bool current() override;
    void service() override;
    bool acknowledge(std::uint32_t,std::uint32_t) override;
    bool command(std::uint8_t,const std::uint8_t*,std::size_t);
    void fail(PresentationFault);
    bool allocate();
    void release();
    static std::uint32_t milliseconds(void*);
    static void yield(void*);
    PresentationJob job_{};
    PresentationOptions options_{};
    PresentationSnapshot state_{};
    std::unique_ptr<DesktopFramePresenter> frames_;
    // First band is borrowed from the suspended local presenter; only the
    // second band is heap-owned. Both remain live until the release fence.
    std::uint8_t* bands_[2]{};
    DesktopImageLease retained_{};
    unsigned clearRow_=0;
    bool clearPending_=false,stopping_=false;
    std::uint32_t touchReadAt_=0;
};
// Reuse the native control/status mailbox at a completed-band service point.
void serviceDesktopPresentation(DesktopPresentationOwner&);
} // namespace csos
