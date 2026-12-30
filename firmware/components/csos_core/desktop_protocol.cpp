#include "csos/desktop_protocol.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
namespace {
constexpr std::uint32_t knownCapabilities=511,desktopBase=DesktopJpeg|DesktopInput;
std::uint16_t u16(const std::uint8_t* bytes) { return std::uint16_t(bytes[0]) | std::uint16_t(bytes[1])<<8; }
std::uint32_t u32(const std::uint8_t* bytes) {
    return std::uint32_t(bytes[0]) | std::uint32_t(bytes[1])<<8 | std::uint32_t(bytes[2])<<16 | std::uint32_t(bytes[3])<<24;
}
void put32(std::uint8_t* out,std::uint32_t value) { for(unsigned i=0;i<4;++i) out[i]=static_cast<std::uint8_t>(value>>(8*i)); }
bool validChallenge(const DesktopChallenge& challenge) {
    DesktopChallenge parsed;
    return parseDesktopChallenge(challenge.bytes.data(),challenge.bytes.size(),parsed)
        && parsed.session==challenge.session && parsed.capabilities==challenge.capabilities;
}
}
bool parseDesktopChallenge(const std::uint8_t* bytes,std::size_t size,DesktopChallenge& out) {
    out={};
    if(!bytes || size!=29 || std::memcmp(bytes,"CSOS",4) || bytes[4]!=1) return false;
    const auto session=u32(bytes+5),caps=u32(bytes+25);
    if(!session || (caps&~knownCapabilities)) return false;
    std::copy_n(bytes,29,out.bytes.begin()); out.session=session; out.capabilities=caps;
    return true;
}
bool makeDesktopReplyPrefix(const DesktopChallenge& challenge,DesktopRole role,std::uint32_t requested,
    std::uint32_t attempt,DesktopReplyPrefix& out) {
    out={};
    if(!validChallenge(challenge) || !attempt || (requested&~knownCapabilities)) return false;
    if(role==DesktopRole::Probe) { if(requested) return false; }
    else if(role!=DesktopRole::Desktop || (requested&challenge.capabilities&desktopBase)!=desktopBase) return false;
    DesktopReplyPrefix prefix{'C','S','O','C',1,static_cast<std::uint8_t>(role),64,1,240,0};
    put32(prefix.data()+10,role==DesktopRole::Probe?desktopProbeImageLimit:desktopImageLimit);
    put32(prefix.data()+14,requested); put32(prefix.data()+18,attempt);
    out=prefix; return true;
}
bool parseDesktopAcceptance(const std::uint8_t* bytes,std::size_t size,const DesktopChallenge& challenge,
    const DesktopReplyPrefix& prefix,DesktopAcceptance& out) {
    out={}; DesktopReplyPrefix expected;
    if(!makeDesktopReplyPrefix(challenge,static_cast<DesktopRole>(prefix[5]),u32(prefix.data()+14),u32(prefix.data()+18),expected)
        || prefix!=expected || !bytes || size<22 || size>85) return false;
    const auto caps=u32(prefix.data()+14)&challenge.capabilities;
    if(bytes[0]!='O' || bytes[1] || std::size_t(u16(bytes+2))+8!=size || u32(bytes+4)!=challenge.session
        || bytes[8]!=prefix[5] || !u16(bytes+9) || !u16(bytes+11) || u32(bytes+13)!=caps
        || u32(bytes+17)!=u32(prefix.data()+18) || bytes[21]>63 || std::size_t(bytes[21])+22!=size) return false;
    for(std::size_t i=22;i<size;++i) if(bytes[i]<32 || bytes[i]>126) return false;
    DesktopAcceptance result{};
    result.role=static_cast<DesktopRole>(bytes[8]); result.width=u16(bytes+9); result.height=u16(bytes+11);
    result.capabilities=caps; result.attempt=u32(bytes+17);
    std::copy_n(bytes+22,bytes[21],result.name);
    out=result; return true;
}
namespace {
bool recordShape(std::uint8_t kind,std::size_t size,DesktopRecordDirection direction,DesktopRecordContext context) {
    if(!context.session || (context.capabilities&~knownCapabilities)
        || (context.capabilities&desktopBase)!=desktopBase) return false;
    std::size_t minimum=0,maximum=0; std::uint32_t required=0;
    if(direction==DesktopRecordDirection::FromHost) {
        switch(kind) {
        case 'T': minimum=13; maximum=12+desktopImageLimit; required=DesktopJpeg; break;
        case 'J': minimum=13; maximum=12+desktopImageLimit; required=DesktopLossless; break;
        case 'b': minimum=27; maximum=12+desktopImageLimit; required=DesktopLossless|DesktopPackedLossless; break;
        case 'F': minimum=maximum=11; required=DesktopJpeg; break;
        case 'H': break;
        case 'X': minimum=maximum=1; break;
        case 'M': minimum=1; maximum=421; required=DesktopTemperatures; break;
        case 'S': minimum=maximum=242; required=DesktopDuplex; break;
        case 'a': case 'i': minimum=maximum=5; required=DesktopDuplex; break;
        default: return false;
        }
    } else if(direction==DesktopRecordDirection::ToHost) {
        switch(kind) {
        case 'K': minimum=2; maximum=23; required=DesktopInput; break;
        case 'M': minimum=maximum=4; required=DesktopInput; break;
        case 'B': case 'W': minimum=maximum=2; required=DesktopInput; break;
        case 'Z': case 'Q': case 'C': case 'L': minimum=maximum=1; required=DesktopJpeg; break;
        case 'G': minimum=maximum=1; required=DesktopTemperatures; break;
        case 'N': case 'R': required=DesktopJpeg; break;
        case 'A': minimum=maximum=4; required=DesktopJpeg; break;
        case 'c': minimum=maximum=8; required=DesktopImageAdmission; break;
        case 'P': break;
        case 'D': minimum=maximum=9; required=DesktopTouch; break;
        case 'V': minimum=maximum=8; required=DesktopPan; break;
        case 'Y': minimum=maximum=1; required=DesktopLossless; break;
        case 'a': case 'U': minimum=maximum=1; required=DesktopDuplex; break;
        case 'u': minimum=maximum=5; required=DesktopDuplex; break;
        case 'm': minimum=maximum=128; required=DesktopDuplex; break;
        default: return false;
        }
    } else return false;
    return size>=minimum && size<=maximum && (context.capabilities&required)==required;
}
bool recordHeader(const DesktopRecordHeader& header,DesktopRecordDirection direction,DesktopRecordContext context) {
    return header.session==context.session && recordShape(header.kind,header.size,direction,context);
}
bool ascii(const std::uint8_t* bytes,std::size_t size) {
    for(std::size_t i=0;i<size;++i) if(bytes[i]<32 || bytes[i]>126) return false;
    return true;
}
int signed16(const std::uint8_t* bytes) { const auto value=u16(bytes); return value>32767?int(value)-65536:int(value); }
}
bool parseDesktopRecordHeader(const std::uint8_t* bytes,std::size_t size,DesktopRecordDirection direction,
    DesktopRecordContext context,DesktopRecordHeader& out) {
    out={}; if(!bytes || size!=8 || bytes[1]) return false;
    const DesktopRecordHeader header{bytes[0],u16(bytes+2),u32(bytes+4)};
    if(!recordHeader(header,direction,context)) return false;
    out=header; return true;
}
bool makeDesktopRecordHeader(std::uint8_t kind,std::size_t size,DesktopRecordDirection direction,
    DesktopRecordContext context,std::array<std::uint8_t,8>& out) {
    out={}; if(!recordShape(kind,size,direction,context)) return false;
    out[0]=kind; out[2]=static_cast<std::uint8_t>(size); out[3]=static_cast<std::uint8_t>(size>>8);
    put32(out.data()+4,context.session); return true;
}
bool parseDesktopImageHeader(const DesktopRecordHeader& header,const std::uint8_t* bytes,std::size_t size,
    DesktopRecordContext context,DesktopImageRecord& out) {
    out={};
    if(!recordHeader(header,DesktopRecordDirection::FromHost,context) || (header.kind!='T' && header.kind!='J' && header.kind!='b')
        || !bytes || size!=12) return false;
    const auto x=u16(bytes),y=u16(bytes+2),width=u16(bytes+4),height=u16(bytes+6);
    const auto encoded=u32(bytes+8);
    if(!encoded || encoded>desktopImageLimit || encoded!=std::uint32_t(header.size-12)
        || x>=320 || y>=240 || !width || !height || width>320-x || height>240-y
        || (header.kind=='J' && height>16)) return false;
    out={x,y,width,height,encoded,header.kind=='J'||header.kind=='b',header.kind=='b'}; return true;
}
bool validateDesktopPackedImage(const DesktopImageRecord& image,const std::uint8_t* bytes,std::size_t size) {
    if(!image.packed || !image.lossless || !bytes || size!=image.encodedBytes || size<15 || size>desktopImageLimit
        || image.x>=320 || image.y>=240 || !image.width || !image.height
        || image.width>320-image.x || image.height>240-image.y
        || image.x%32 || image.y%16 || image.width%32 || image.height%16)return false;
    const auto count=u16(bytes);if(!count || count>15)return false;
    std::size_t at=2;unsigned row=image.y;
    for(unsigned i=0;i<count;++i) {
        if(size-at<12)return false;
        const auto* part=bytes+at;const auto height=u16(part+6);const auto encoded=u32(part+8);at+=12;
        if(u16(part)!=image.x || u16(part+2)!=row || u16(part+4)!=image.width || !height || height>16
            || height!=std::min(16u,unsigned(image.y+image.height-row)) || !encoded || encoded>size-at)return false;
        row+=height;at+=encoded;
    }
    return at==size && row==image.y+image.height;
}
bool validateDesktopSmallRecord(const DesktopRecordHeader& header,const std::uint8_t* bytes,std::size_t size,
    DesktopRecordDirection direction,DesktopRecordContext context) {
    if(!recordHeader(header,direction,context) || size!=header.size || (size && !bytes)) return false;
    if(direction==DesktopRecordDirection::ToHost) {
        switch(header.kind) {
        case 'K': return bytes[0]<=1 && ascii(bytes+1,size-1);
        case 'B': return bytes[0]<=2 && bytes[1]<=1;
        case 'Q': return bytes[0]<=2;
        case 'C': case 'G': case 'U': return bytes[0]<=1;
        case 'A': return u32(bytes)!=0;
        case 'c': {
            const auto limit=std::uint64_t(u32(bytes))|(std::uint64_t(u32(bytes+4))<<32);
            return limit>=2 && limit<=4294967297ULL;
        }
        case 'D': return u32(bytes) && u16(bytes+4)<320 && u16(bytes+6)<240 && bytes[8]<=1;
        case 'V': return u32(bytes) && signed16(bytes+4)>=-32 && signed16(bytes+4)<=32
            && signed16(bytes+6)>=-32 && signed16(bytes+6)<=32;
        case 'u': return u16(bytes) && u16(bytes+2) && bytes[4]<=1;
        case 'm': return u16(bytes) && u16(bytes+2);
        default: return true; // Known shape; optional a/Y negotiation belongs to its owner.
        }
    }
    switch(header.kind) {
    case 'T': case 'J': return false; // Metadata/body lease has its separate bounded path.
    case 'F': {
        const auto allowed=(DesktopFrameStretched|DesktopFramePlaybackActive|DesktopFrameCursorHidden)|desktopFrameCapabilityFlags(context.capabilities);
        return u32(bytes) && u16(bytes+4) && bytes[6]<bytes[7] && bytes[8]<=2 && bytes[9]
            && !(bytes[10]&~allowed) && (!(bytes[DesktopFrameFlags]&DesktopFramePlaybackActive) || (context.capabilities&DesktopDuplex));
    }
    case 'X': return bytes[0]<=5;
    case 'S': return u16(bytes)==240;
    case 'i': return u16(bytes) && u16(bytes+2) && bytes[4]<=3;
    case 'M': {
        if(bytes[0]>12) return false;
        std::size_t at=1;
        for(unsigned i=0;i<bytes[0];++i) {
            if(at>=size) return false;
            const auto length=bytes[at++];
            if(length>32 || size-at<std::size_t(length)+2 || !ascii(bytes+at,length)) return false;
            at+=length+2;
        }
        return at==size;
    }
    default: return true;
    }
}
} // namespace csos
