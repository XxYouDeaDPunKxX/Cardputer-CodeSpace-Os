#include "csos/desktop_uplink.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
DesktopUplinkResult DesktopUplink::enqueue(const DesktopRecordHeader& record,const std::uint8_t* bytes,std::size_t size,std::uint32_t now) {
    if(failed_) return DesktopUplinkResult::Fault;
    std::array<std::uint8_t,8> header{};
    if(!validateDesktopSmallRecord(record,bytes,size,DesktopRecordDirection::ToHost,context_)
        || !makeDesktopRecordHeader(record.kind,size,DesktopRecordDirection::ToHost,context_,header))
        return DesktopUplinkResult::Invalid;
    if(record.kind=='m') {
        if(micCount_==microphone_.size()) return DesktopUplinkResult::Busy;
        auto& packet=microphone_[(micHead_+micCount_)%microphone_.size()];
        std::copy(header.begin(),header.end(),packet.bytes.begin());
        std::memcpy(packet.bytes.data()+header.size(),bytes,size); packet.at=now; ++micCount_;
        return DesktopUplinkResult::Queued;
    }
    if(header.size()+size>controls_[0].bytes.size()) return DesktopUplinkResult::Invalid;
    const bool audio=record.kind=='a' || record.kind=='U' || record.kind=='u';
    if((record.kind=='M' && controlCount_>=12) || (audio && controlCount_==controls_.size()))
        return DesktopUplinkResult::Busy;
    if(controlCount_==controls_.size()) { failed_=true; return DesktopUplinkResult::Fault; }
    unsigned position=controlCount_;
    if(audio) {
        position=0;
        while(position<controlCount_) {
            const auto kind=controls_[(controlHead_+position)%controls_.size()].bytes[0];
            if(kind!='a' && kind!='U' && kind!='u') break;
            ++position;
        }
        // Keep priority over ordinary commands without reversing start/stop.
        for(unsigned i=controlCount_;i>position;--i)
            controls_[(controlHead_+i)%controls_.size()]=controls_[(controlHead_+i-1)%controls_.size()];
    }
    auto& packet=controls_[(controlHead_+position)%controls_.size()];
    std::copy(header.begin(),header.end(),packet.bytes.begin());
    if(size) std::memcpy(packet.bytes.data()+header.size(),bytes,size);
    packet.size=static_cast<std::uint8_t>(header.size()+size); ++controlCount_;
    return DesktopUplinkResult::Queued;
}
std::size_t DesktopUplink::batch(std::uint8_t* output,std::size_t capacity,std::uint32_t now) {
    static_assert(16*64+2*136+16<=MaxBatchBytes,"Leave room for the RX owner cumulative image grant");
    if(failed_ || !output || capacity<MaxBatchBytes) return 0;
    std::size_t used=0;
    while(controlCount_) {
        const auto& packet=controls_[controlHead_];
        std::memcpy(output+used,packet.bytes.data(),packet.size); used+=packet.size;
        controlHead_=(controlHead_+1)%controls_.size(); --controlCount_;
    }
    // Let ready pairs recover on subsequent transport turns. A lone packet
    // waits for a partner only until its own age reaches the batching deadline.
    if(micCount_>=2 || (micCount_ && now-microphone_[micHead_].at>=20u)) {
        for(unsigned i=0;i<2 && micCount_;++i) {
            const auto& packet=microphone_[micHead_];
            micHead_=(micHead_+1)%microphone_.size(); --micCount_;
            if(now-packet.at>120u) continue;
            std::memcpy(output+used,packet.bytes.data(),packet.bytes.size()); used+=packet.bytes.size();
        }
    }
    return used;
}
} // namespace csos
