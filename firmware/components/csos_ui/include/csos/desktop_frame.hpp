#pragma once
#include "csos/desktop_image.hpp"
namespace csos {
class DesktopFramePort {
public:
    virtual ~DesktopFramePort()=default;
    virtual bool current()=0;
    // Same owner, only after completed output; no image/ACK ownership transfer.
    virtual void service()=0;
    // Nonblocking essential ACK enqueue, not socket I/O or proof of host receipt.
    virtual bool acknowledge(std::uint32_t session,std::uint32_t frame)=0;
};
struct DesktopPresentationClock {
    std::uint32_t (*now)(void*)=nullptr;
    void (*yield)(void*)=nullptr;
    void* context=nullptr;
};
enum class DesktopPresentationFault : std::uint8_t { None,Invalid,Decode,Transfer,Cancelled,Ack,Sequence };
class DesktopFramePresenter final : private DesktopBandPort {
public:
    DesktopFramePresenter(DesktopRecordContext context,ExternalDisplay& display,DesktopBandStorage first,
        DesktopBandStorage second,DesktopFramePort& port,DesktopPresentationClock clock)
        :context_(context),display_(display),bands_{first,second},port_(port),clock_(clock) {}
    DesktopFramePresenter(const DesktopFramePresenter&)=delete;
    DesktopFramePresenter& operator=(const DesktopFramePresenter&)=delete;
    bool image(const DesktopRecordHeader&,const DesktopImageRecord&,const std::uint8_t*,std::size_t);
    bool frame(const DesktopRecordHeader&,const std::uint8_t*,std::size_t);
    // Fences existing output even after cancellation. False retains caller bands.
    bool close();
    DesktopPresentationFault fault() const { return fault_; }
    std::uint32_t presentedFrame() const { return presentedFrame_; }
private:
    bool valid();
    bool current();
    bool fail(DesktopPresentationFault);
    bool fence(bool checkCurrent);
    DesktopBandStorage acquire(PixelRegion) override;
    bool submit(PixelRegion,const std::uint8_t*,std::size_t) override;
    bool finish() override;
    DesktopRecordContext context_;
    ExternalDisplay& display_;
    DesktopBandStorage bands_[2];
    DesktopFramePort& port_;
    DesktopPresentationClock clock_;
    DesktopPresentationFault fault_=DesktopPresentationFault::None;
    const std::uint8_t* pendingBytes_=nullptr;
    std::uint32_t submittedAt_=0,presentedFrame_=0;
    // Clock read is compiled out with the media hooks; no tracing buffer.
    std::uint32_t observedSubmitUs_=0;
    unsigned nextBand_=0;
    bool imageSeen_=false,closed_=false;
};
} // namespace csos
