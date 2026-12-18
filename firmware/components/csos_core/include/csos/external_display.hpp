#pragma once

#include <cstddef>
#include <cstdint>
#include <atomic>

namespace csos {

struct PixelRegion { int x, y, width, height; };
struct RawTouch {
    bool pressed = false;
    std::uint16_t x = 0, y = 0, pressure = 0;
    // Independent PENIRQ observation; contact may exist without a valid ADC point.
    bool contact = false;
};
enum class DisplayResult : std::uint8_t { Ok, Busy, NotReady, Invalid, Fault };

class DisplayPort {
public:
    virtual ~DisplayPort() = default;
    virtual bool initialize() = 0;
    // Checked command setup only; no pixel buffer is borrowed here.
    virtual bool beginImage(PixelRegion) = 0;
    // Owner has drained pixels; discard only the backend's streaming state.
    virtual void endImage() = 0;
    // False means no queued transfer retains the supplied buffer.
    virtual bool submit(PixelRegion, const std::uint8_t*, std::size_t) = 0;
    virtual bool completed() = 0;
    // Native port may block for at most one 1ms tick; portable ports can poll.
    virtual bool waitCompletion() { return completed(); }
    virtual bool readTouch(RawTouch&) = 0;
    virtual bool setBrightness(std::uint8_t) { return false; }
    virtual bool close() = 0;
};

// Single-owner external display. Successful submission retains the caller's
// buffer until completion is observed. Completion means SPI transfer, not scanout.
class ExternalDisplay {
public:
    static constexpr int Width = 320, Height = 240;
    static constexpr std::size_t MaxRegionBytes = Width * 16 * 2;
    explicit ExternalDisplay(DisplayPort& port) : port_(port) {}
    ExternalDisplay(const ExternalDisplay&) = delete;
    ExternalDisplay& operator=(const ExternalDisplay&) = delete;
    DisplayResult initialize();
    DisplayResult beginImage(PixelRegion region);
    DisplayResult endImage();
    // Incomplete or faulted image cleanup still waits for borrowed pixels.
    DisplayResult abortImage();
    DisplayResult present(PixelRegion region, const std::uint8_t* bytes, std::size_t size);
    DisplayResult pollCompletion();
    DisplayResult waitCompletion();
    DisplayResult readTouch(RawTouch& out);
    // Independent PWM operation: does not acquire or release pending pixels.
    // May run on the application task during presentation: the PWM has one
    // caller and the panel lifetime is stable until that owner has released.
    // A PWM error still permits the outstanding image fence/cleanup.
    DisplayResult setBrightness(std::uint8_t value);
    DisplayResult close();
    bool pending() const { return pending_; }

private:
    enum class State : std::uint8_t { Closed, Ready, Fault };
    DisplayResult fail();
    DisplayResult completion(bool wait);
    DisplayPort& port_;
    std::atomic<State> state_{State::Closed};
    bool pending_ = false;
    PixelRegion image_{};
    int nextImageY_ = 0;
};

} // namespace csos
