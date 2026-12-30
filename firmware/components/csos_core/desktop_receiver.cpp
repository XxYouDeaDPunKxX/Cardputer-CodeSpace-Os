#include "csos/desktop_receiver.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
DesktopReceiveProgress DesktopReceiver::fail(DesktopReceiveFault fault,std::size_t consumed) {
    if(fault_==DesktopReceiveFault::Cleanup) return {consumed,DesktopReceiveStatus::Failed,fault_};
    fault_=fault;
    if(lease_.bytes) {
        if(port_.discard(lease_)) lease_={};
        else fault_=DesktopReceiveFault::Cleanup;
    }
    return {consumed,DesktopReceiveStatus::Failed,fault_};
}
DesktopReceiveProgress DesktopReceiver::wait(std::uint32_t now,std::size_t consumed) {
    if(!blocked_) { blocked_=true; blockedAt_=now; }
    if(now-blockedAt_>=2000u) return fail(DesktopReceiveFault::BackpressureTimeout,consumed);
    return {consumed,DesktopReceiveStatus::Backpressure,DesktopReceiveFault::None};
}
DesktopReceiveProgress DesktopReceiver::push(const std::uint8_t* bytes,std::size_t size,std::uint32_t now) {
    if(fault_!=DesktopReceiveFault::None) return {0,DesktopReceiveStatus::Failed,fault_};
    if((size && !bytes) || (eof_ && size)) return fail(DesktopReceiveFault::Protocol);
    if(eof_ && phase_!=Phase::Publish && !(phase_==Phase::Header && !filled_))
        return fail(DesktopReceiveFault::Truncated);
    std::size_t consumed=0;
    for(;;) {
        if(blocked_ && now-blockedAt_>=2000u) return fail(DesktopReceiveFault::BackpressureTimeout,consumed);
        if(phase_==Phase::Reserve) {
            const auto result=port_.reserve(image_,lease_);
            if(result==DesktopTransferResult::Busy) return wait(now,consumed);
            if(result!=DesktopTransferResult::Accepted || !lease_.bytes || lease_.capacity!=desktopImageLimit
                || lease_.session!=context_.session || !lease_.ticket || lease_.slot>=2)
                return fail(DesktopReceiveFault::Sink,consumed);
            blocked_=false; filled_=0; phase_=Phase::Image;
        }
        if(phase_==Phase::Publish) {
            const bool image=header_.kind=='T' || header_.kind=='J' || header_.kind=='b';
            const auto result=image?port_.publishImage(header_,image_,lease_):
                port_.publishSmall(header_,small_.data(),header_.size);
            if(result==DesktopTransferResult::Busy) return wait(now,consumed);
            if(result!=DesktopTransferResult::Accepted) return fail(DesktopReceiveFault::Sink,consumed);
            lease_={}; blocked_=false; filled_=0; phase_=Phase::Header;
        }
        if(consumed==size) {
            if(eof_) {
                if(phase_==Phase::Header && !filled_) return {consumed,DesktopReceiveStatus::Ended,DesktopReceiveFault::None};
                return fail(DesktopReceiveFault::Truncated,consumed);
            }
            return {consumed,DesktopReceiveStatus::NeedData,DesktopReceiveFault::None};
        }
        auto* destination=phase_==Phase::Header?headerBytes_.data():phase_==Phase::Image?lease_.bytes:small_.data();
        const std::size_t expected=phase_==Phase::Header?headerBytes_.size():phase_==Phase::Metadata?12u:
            phase_==Phase::Image?image_.encodedBytes:header_.size;
        const auto count=std::min(size-consumed,expected-filled_);
        std::memcpy(destination+filled_,bytes+consumed,count); consumed+=count; filled_+=count;
        if(filled_!=expected) continue;
        if(phase_==Phase::Header) {
            if(!parseDesktopRecordHeader(headerBytes_.data(),headerBytes_.size(),DesktopRecordDirection::FromHost,context_,header_))
                return fail(DesktopReceiveFault::Protocol,consumed);
            filled_=0;
            if(header_.kind=='T' || header_.kind=='J' || header_.kind=='b') phase_=Phase::Metadata;
            else phase_=header_.size?Phase::Small:Phase::Publish;
        } else if(phase_==Phase::Metadata) {
            if(!parseDesktopImageHeader(header_,small_.data(),12,context_,image_))
                return fail(DesktopReceiveFault::Protocol,consumed);
            phase_=Phase::Reserve;
        } else {
            if(phase_==Phase::Small && !validateDesktopSmallRecord(header_,small_.data(),header_.size,
                DesktopRecordDirection::FromHost,context_)) return fail(DesktopReceiveFault::Protocol,consumed);
            if(phase_==Phase::Image && image_.packed && !validateDesktopPackedImage(image_,lease_.bytes,image_.encodedBytes))
                return fail(DesktopReceiveFault::Protocol,consumed);
            phase_=Phase::Publish;
        }
    }
}
DesktopReceiveProgress DesktopReceiver::end(std::uint32_t now) { eof_=true; return tick(now); }
DesktopReceiveProgress DesktopReceiver::cancel() {
    return fault_==DesktopReceiveFault::None?fail(DesktopReceiveFault::Cancelled):DesktopReceiveProgress{0,DesktopReceiveStatus::Failed,fault_};
}
} // namespace csos
