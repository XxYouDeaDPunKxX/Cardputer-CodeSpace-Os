#include "csos/desktop_image.hpp"
#include "image_fixtures.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
struct BandSink final : DesktopBandPort {
    std::array<std::array<std::uint8_t,10240>,2> bands{};
    std::vector<std::uint8_t> pixels;
    std::vector<PixelRegion> regions;
    std::vector<std::uint8_t> retainedCopy;
    const std::uint8_t* retained=nullptr;
    PixelRegion expected{};
    unsigned acquired=0,submitted=0,finished=0,failAcquireAt=0,failSubmitAt=0;
    bool failFinish=false,reenter=false;
    explicit BandSink(PixelRegion region):pixels(region.width*region.height*2,0x55),expected(region) {}
    DesktopBandStorage acquire(PixelRegion region) override {
        if(reenter) {
            reenter=false;
            CHECK(decodeDesktopImage({0,0,32,32,static_cast<std::uint32_t>(red420.size()),false},
                red420.data(),red420.size(),*this)==DesktopImageResult::Busy);
        }
        if(++acquired==failAcquireAt) return {};
        CHECK(region.width==expected.width && region.height>=1 && region.height<=16 && region.x==expected.x);
        auto* bytes=bands[(acquired-1)%2].data();
        CHECK(bytes!=retained); // previous DMA may still read the other whole band
        return {bytes,bands[0].size()};
    }
    bool submit(PixelRegion region,const std::uint8_t* bytes,std::size_t size) override {
        if(retained) CHECK(std::memcmp(retained,retainedCopy.data(),retainedCopy.size())==0);
        if(++submitted==failSubmitAt) return false;
        CHECK(size==static_cast<unsigned>(region.width*region.height*2));
        CHECK(region.y==expected.y+static_cast<int>(regions.empty()?0:regions.back().y+regions.back().height-expected.y));
        CHECK(bytes==bands[0].data() || bytes==bands[1].data());
        for(int row=0;row<region.height;++row)
            std::memcpy(pixels.data()+((region.y-expected.y+row)*expected.width)*2,bytes+row*region.width*2,region.width*2);
        retained=bytes; retainedCopy.assign(bytes,bytes+size); regions.push_back(region); return true;
    }
    bool finish() override {
        ++finished;
        if(retained) CHECK(std::memcmp(retained,retainedCopy.data(),retainedCopy.size())==0);
        if(failFinish) return false;
        retained=nullptr; return true;
    }
};
unsigned scenarios=0;
void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
template<std::size_t N> DesktopImageResult decode(const std::array<std::uint8_t,N>& bytes,DesktopImageRecord image,BandSink& sink) {
    image.encodedBytes=N; return decodeDesktopImage(image,bytes.data(),bytes.size(),sink);
}
int main() {
    {
        BandSink sink({7,9,32,32}); sink.reenter=true;
        CHECK(decode(red420,{7,9,32,32,0,false},sink)==DesktopImageResult::Ok);
        CHECK(sink.regions.size()==2 && sink.finished==1 && !sink.retained);
        for(unsigned i=0;i<sink.pixels.size();i+=2) {
            const auto word=unsigned(sink.pixels[i])*256+sink.pixels[i+1];
            CHECK((word&0xf800)>=0xf000 && (word&0x07e0)<=0x40 && (word&31)<=2);
        }
        pass("actual baseline JPEG420 copies RGB888 into two stable high-byte-first red RGB565 bands");
    }
    {
        BandSink sink({0,0,319,17}); CHECK(decode(grayOdd,{0,0,319,17,0,false},sink)==DesktopImageResult::Ok);
        CHECK(sink.regions.back().y+sink.regions.back().height==17);
        for(unsigned i=0;i<sink.pixels.size();i+=2) {
            const auto word=unsigned(sink.pixels[i])*256+sink.pixels[i+1];
            CHECK((word>>11)>=15 && (word>>11)<=17 && ((word>>5)&63)>=31 && ((word>>5)&63)<=33 && (word&31)>=15 && (word&31)<=17);
        }
        BandSink full({0,0,320,17}); CHECK(decode(green444,{0,0,320,17,0,false},full)==DesktopImageResult::Ok);
        for(unsigned i=0;i<full.pixels.size();i+=2) {
            const auto word=unsigned(full.pixels[i])*256+full.pixels[i+1]; CHECK((word&0x7e0)>=0x780 && (word&0xf800)<=0x800 && (word&31)<=2);
        }
        pass("actual grayscale odd-edge and JPEG444 full-width images cover every row exactly");
    }
    {
        BandSink sink({2,3,2,2}); CHECK(decode(lossless,{2,3,2,2,0,true},sink)==DesktopImageResult::Ok);
        const std::vector<std::uint8_t> literal{0xf8,0,0x07,0xe0,0,0x1f,0xff,0xff};
        CHECK(sink.pixels==literal && sink.submitted==1 && sink.finished==1);
        BandSink whole({0,0,320,16});
        CHECK(decode(fullLossless,{0,0,320,16,0,true},whole)==DesktopImageResult::Ok && whole.submitted==1);
        for(unsigned i=0;i<whole.pixels.size();i+=2) CHECK(whole.pixels[i]==0xf8 && whole.pixels[i+1]==0);
        pass("actual pinned zlib produces literal high-byte-first RGB565 without byte swapping");
    }
    {
        BandSink mismatch({0,0,31,32}); CHECK(decode(red420,{0,0,31,32,0,false},mismatch)==DesktopImageResult::Invalid);
        CHECK(!mismatch.acquired && !mismatch.submitted);
        BandSink bounds({0,0,32,32}); CHECK(decode(red420,{300,0,32,32,0,false},bounds)==DesktopImageResult::Invalid);
        CHECK(!bounds.acquired);
        auto bad=red420; bad[0]=0;
        CHECK(decode(bad,{0,0,32,32,0,false},bounds)==DesktopImageResult::Decode && !bounds.submitted);
        CHECK(decodeDesktopImage({0,0,32,32,8,false},red420.data(),8,bounds)!=DesktopImageResult::Ok);
        pass("declared JPEG dimensions bounds and truncated/corrupt encoding never report a presented image");
    }
    {
        BandSink sink({0,0,2,2}); auto crc=lossless; crc.back()^=1;
        CHECK(decode(crc,{0,0,2,2,0,true},sink)==DesktopImageResult::Decode && !sink.submitted);
        auto trailing=std::vector<std::uint8_t>(lossless.begin(),lossless.end()); trailing.push_back(0);
        CHECK(decodeDesktopImage({0,0,2,2,static_cast<std::uint32_t>(trailing.size()),true},trailing.data(),trailing.size(),sink)==DesktopImageResult::Decode);
        BandSink tooSmall({0,0,1,1});
        CHECK(decode(lossless,{0,0,1,1,0,true},tooSmall)==DesktopImageResult::Decode && !tooSmall.submitted);
        CHECK(decode(lossless,{0,0,1,17,0,true},sink)==DesktopImageResult::Invalid);
        pass("zlib checksum trailing bytes and decompressed-size mismatch fail before output submission");
    }
    {
        BandSink sink({0,0,32,32}); sink.failAcquireAt=2;
        CHECK(decode(red420,{0,0,32,32,0,false},sink)==DesktopImageResult::Output && sink.finished==1 && !sink.retained);
        BandSink refused({0,0,32,32}); refused.failSubmitAt=1;
        CHECK(decode(red420,{0,0,32,32,0,false},refused)==DesktopImageResult::Output && refused.finished==1);
        BandSink pending({0,0,32,32}); pending.failFinish=true;
        CHECK(decode(red420,{0,0,32,32,0,false},pending)==DesktopImageResult::Output && pending.retained);
        pass("output failure fences prior work and failed final completion retains caller-owned bands");
    }
    std::printf("Desktop image: %u actual pinned codec/band-lifetime scenarios passed.\n",scenarios);
}
