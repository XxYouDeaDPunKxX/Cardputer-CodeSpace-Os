#include "csos/desktop_image.hpp"
#include "csos/media_telemetry_hooks.hpp"
#include "JPEGDEC.h"
#include "lgfx/utility/lgfx_miniz.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <new>
namespace csos {
namespace {
union CodecWorkspace {
    JPEGDEC jpeg;
    lgfx_tinfl_decompressor inflater;
    CodecWorkspace() {}
};
alignas(16) CodecWorkspace workspace;
std::atomic_flag working=ATOMIC_FLAG_INIT;
struct Guard {~Guard(){working.clear(std::memory_order_release);}};
struct Decode {
    const DesktopImageRecord& image;
    DesktopBandPort& port;
    DesktopBandStorage band{};
    PixelRegion region{};
    unsigned nextX=0,nextY=0;
    bool outputFailed=false;
    static int draw(JPEGDRAW* d) {
        auto& self=*static_cast<Decode*>(d->pUser);
        if(!d->pPixels || d->iBpp!=16 || d->x!=int(self.nextX) || d->y!=int(self.nextY)
            || d->iWidthUsed<=0 || d->iWidthUsed>d->iWidth || d->iHeight<=0 || d->iHeight>16
            || self.nextY>=self.image.height || self.nextX+unsigned(d->iWidthUsed)>self.image.width)return 0;
        const auto rows=std::min(unsigned(d->iHeight),unsigned(self.image.height)-self.nextY);
        if(!self.nextX) {
            self.region={self.image.x,int(self.image.y+self.nextY),self.image.width,int(rows)};
            self.band=self.port.acquire(self.region);
            if(!self.band.bytes || self.band.capacity<std::size_t(self.image.width)*rows*2) {
                self.outputFailed=true;return 0;
            }
        }else if(rows!=unsigned(self.region.height))return 0;
        // Reassemble MCU rows into the existing full-width DMA band. The
        // presenter owns alternation and fences any band still held by DMA.
        for(unsigned row=0;row<rows;++row)
            std::memcpy(self.band.bytes+(std::size_t(row)*self.image.width+self.nextX)*2,
                d->pPixels+row*d->iWidth,std::size_t(d->iWidthUsed)*2);
        self.nextX+=d->iWidthUsed;
        if(self.nextX==self.image.width) {
            if(!self.port.submit(self.region,self.band.bytes,std::size_t(self.image.width)*rows*2)) {
                self.outputFailed=true;return 0;
            }
            self.nextX=0;self.nextY+=rows;self.band={};
        }
        return 1;
    }
};
DesktopImageResult inflateBand(const DesktopImageRecord& image,const std::uint8_t* bytes,std::size_t size,DesktopBandPort& port) {
    DesktopImageResult result=DesktopImageResult::Decode;
    auto* inflate=new(&workspace.inflater) lgfx_tinfl_decompressor;
    lgfx_tinfl_init(inflate);
    const PixelRegion region{image.x,image.y,image.width,image.height};
    const auto band=port.acquire(region);
    const auto expected=std::size_t(image.width)*image.height*2;
    if(!band.bytes || band.capacity<expected)result=DesktopImageResult::Output;
    else {
        std::size_t input=size,output=expected;
        const auto status=lgfx_tinfl_decompress(inflate,bytes,&input,band.bytes,band.bytes,&output,
            TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
        if(status==TINFL_STATUS_DONE && input==size && output==expected && size>=6) {
            const auto* footer=bytes+size-4;
            const auto checksum=std::uint32_t(footer[0])<<24|std::uint32_t(footer[1])<<16|std::uint32_t(footer[2])<<8|footer[3];
            if(lgfx_mz_adler32(MZ_ADLER32_INIT,band.bytes,output)==checksum)
                result=port.submit(region,band.bytes,expected)?DesktopImageResult::Ok:DesktopImageResult::Output;
        }
    }
    return result;
}
}
DesktopImageResult decodeDesktopImage(const DesktopImageRecord& image,const std::uint8_t* bytes,
    std::size_t size,DesktopBandPort& port) {
    if((image.packed && !image.lossless) || !bytes || !size || size>desktopImageLimit || image.encodedBytes!=size
        || image.x>=320 || image.y>=240 || !image.width || !image.height
        || image.width>320-image.x || image.height>240-image.y || (image.lossless && !image.packed && image.height>16))return DesktopImageResult::Invalid;
    if(working.test_and_set(std::memory_order_acquire))return DesktopImageResult::Busy;
    Guard guard;
    DesktopImageResult result=DesktopImageResult::Decode;
    if(image.lossless) {
        if(!image.packed)result=inflateBand(image,bytes,size,port);
        else if(validateDesktopPackedImage(image,bytes,size)) {
            result=DesktopImageResult::Ok;
            const auto count=std::uint16_t(bytes[0])|std::uint16_t(bytes[1])<<8;
            std::size_t at=2;
            const auto read16=[](const std::uint8_t* p){return std::uint16_t(p[0])|std::uint16_t(p[1])<<8;};
            for(unsigned i=0;i<unsigned(count);++i) {
                const auto* p=bytes+at;
                const auto encoded=std::uint32_t(p[8])|std::uint32_t(p[9])<<8|std::uint32_t(p[10])<<16|std::uint32_t(p[11])<<24;
                const DesktopImageRecord band{std::uint16_t(read16(p)),std::uint16_t(read16(p+2)),std::uint16_t(read16(p+4)),std::uint16_t(read16(p+6)),encoded,true};
                at+=12;result=inflateBand(band,bytes+at,encoded,port);at+=encoded;
                if(result!=DesktopImageResult::Ok)break;
            }
        }else result=DesktopImageResult::Invalid;
    }else {
        const auto started=mediaNow();mediaJpegBackend(false);
        auto& jpeg=*new(&workspace.jpeg) JPEGDEC;
        if(jpeg.openRAM(const_cast<std::uint8_t*>(bytes),int(size),Decode::draw)) {
            if(jpeg.getWidth()!=image.width || jpeg.getHeight()!=image.height)result=DesktopImageResult::Invalid;
            else {
                Decode state{image,port};jpeg.setUserPointer(&state);jpeg.setPixelType(RGB565_BIG_ENDIAN);
                const bool decoded=jpeg.decode(0,0,0)!=0;
                if(state.outputFailed)result=DesktopImageResult::Output;
                else if(decoded && !state.nextX && state.nextY==image.height)result=DesktopImageResult::Ok;
            }
            jpeg.close();
        }
        mediaJpeg(mediaNow()-started);
    }
    if(!port.finish())result=DesktopImageResult::Output;
    return result;
}
}
