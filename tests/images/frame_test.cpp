#include "csos/desktop_frame.hpp"
#include "csos/desktop_uplink.hpp"
#include "csos/media_telemetry_hooks.hpp"
#include "image_fixtures.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
#if CONFIG_CSOS_MEDIA_TELEMETRY
static unsigned jpegCalls,drawCalls,frameCalls,dmaCalls,pixelCalls,transferCalls,transferFailures;
static std::uint32_t microClock,pixelUs,transferUs;
static std::uint32_t observedSession,observedFrame;
namespace csos {
std::uint32_t mediaNow(){return ++microClock;}
void mediaJpeg(std::uint32_t us){CHECK(us);++jpegCalls;}
void mediaJpegBackend(bool block){CHECK(!block);}
void mediaDraw(std::uint32_t us){CHECK(us);++drawCalls;}
void mediaFrame(){++frameCalls;}
void mediaDmaWait(std::uint32_t us){CHECK(us);++dmaCalls;}
void mediaPixelCallback(std::uint32_t us){CHECK(us);++pixelCalls;pixelUs+=us;}
void mediaTransfer(std::uint32_t us,bool completed){CHECK(us);if(completed){++transferCalls;transferUs+=us;}else ++transferFailures;}
void mediaFrameQuality(unsigned quality){CHECK(quality<3);}
void mediaFrameIdentity(std::uint32_t session,std::uint32_t frame){observedSession=session;observedFrame=frame;}
}
#endif
constexpr DesktopRecordContext context{0x12345678,127};
struct Panel final : DisplayPort {
    const std::uint8_t* retained=nullptr;
    std::vector<std::uint8_t> saved;
    bool done=false,refuse=false,touchFailure=false;
    unsigned submitted=0,completedCalls=0;
    unsigned imageStarts=0,imageEnds=0;
    bool imageSetupOk=true;
    PixelRegion imageRegion{};
    bool initialize() override { return true; }
    bool beginImage(PixelRegion r) override { CHECK(!retained);++imageStarts;imageRegion=r;return imageSetupOk; }
    void endImage() override { CHECK(!retained);++imageEnds; }
    bool submit(PixelRegion r,const std::uint8_t* bytes,std::size_t size) override {
        CHECK(!retained && r.width==32 && r.height<=16); ++submitted;
        if(refuse) return false;
        retained=bytes; saved.assign(bytes,bytes+size); done=false; return true;
    }
    bool completed() override {
        ++completedCalls;
        if(!retained) return false;
        CHECK(std::memcmp(retained,saved.data(),saved.size())==0);
        if(!done) return false;
        retained=nullptr; return true;
    }
    bool readTouch(RawTouch&) override { CHECK(!retained); return !touchFailure; }
    bool close() override { return !retained; }
};
struct FramePort final : DesktopFramePort {
    ExternalDisplay& display;
    DesktopUplink uplink{context};
    bool alive=true,ackAvailable=true;
    unsigned ackCalls=0;
    std::uint32_t queued=0;
    explicit FramePort(ExternalDisplay& panel):display(panel) {}
    bool current() override { return alive; }
    void service() override {CHECK(!display.pending());}
    bool acknowledge(std::uint32_t session,std::uint32_t frame) override {
        CHECK(!display.pending() && session==context.session && alive); ++ackCalls;
        if(!ackAvailable) return false;
        const std::uint8_t payload[]{static_cast<std::uint8_t>(frame),static_cast<std::uint8_t>(frame>>8),
            static_cast<std::uint8_t>(frame>>16),static_cast<std::uint8_t>(frame>>24)};
        if(uplink.enqueue({'A',4,session},payload,sizeof payload,0)!=DesktopUplinkResult::Queued) return false;
        queued=frame; return true;
    }
};
struct Clock {
    std::uint32_t time=0xfffffff0u;
    Panel& panel;
    FramePort& port;
    bool complete=true,cancel=false;
    static std::uint32_t now(void* self) { return static_cast<Clock*>(self)->time; }
    static void yield(void* self) {
        auto& clock=*static_cast<Clock*>(self); ++clock.time;
        if(clock.complete) clock.panel.done=true;
#if CONFIG_CSOS_MEDIA_TELEMETRY
        microClock+=1000; // Controlled driver-completion wait, not decoder work.
#endif
        if(clock.cancel) clock.port.alive=false;
    }
    DesktopPresentationClock source() { return {now,yield,this}; }
};
struct Fixture {
    Panel panel;
    ExternalDisplay display{panel};
    FramePort port{display};
    Clock clock{0xfffffff0u,panel,port,true,false};
    alignas(4) std::array<std::uint8_t,10240> first{},second{};
    DesktopFramePresenter presenter{context,display,{first.data(),first.size()},{second.data(),second.size()},port,clock.source()};
    Fixture() { CHECK(display.initialize()==DisplayResult::Ok); }
    bool image() {
        return presenter.image({'T',static_cast<std::uint16_t>(red420.size()+12),context.session},
            {0,0,32,32,static_cast<std::uint32_t>(red420.size()),false},red420.data(),red420.size());
    }
    bool frame(unsigned id=1) {
        const std::uint8_t payload[]{static_cast<std::uint8_t>(id),0,0,0,200,0,0,3,1,1,0};
        return presenter.frame({'F',11,context.session},payload,sizeof payload);
    }
};
unsigned scenarios;
void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
#if CONFIG_CSOS_MEDIA_TELEMETRY
    {
        Fixture f;CHECK(f.image());
        CHECK(transferCalls==f.panel.submitted && transferUs>=2000);
#if CSOS_JPEGDEC_CODEC
        CHECK(pixelCalls==0 && pixelUs==0);
#else
        CHECK(pixelCalls>0 && pixelUs>=1000);
#endif
        jpegCalls=drawCalls=frameCalls=dmaCalls=pixelCalls=transferCalls=transferFailures=0;
        pixelUs=transferUs=0;
    }
#endif
    {
        Fixture f; CHECK(f.image()); CHECK(f.panel.submitted==2 && !f.display.pending() && !f.port.ackCalls);
        CHECK(f.panel.imageStarts==1 && f.panel.imageEnds==1);
        CHECK(f.panel.imageRegion.x==0 && f.panel.imageRegion.y==0 && f.panel.imageRegion.width==32 && f.panel.imageRegion.height==32);
        CHECK(f.frame() && f.port.queued==1 && f.presenter.presentedFrame()==1);
#if CONFIG_CSOS_MEDIA_TELEMETRY
        CHECK(jpegCalls==1 && drawCalls==1 && frameCalls==1 && dmaCalls==2);
        CHECK(observedSession==context.session && observedFrame==1);
#endif
        std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> batch{};
        const std::uint8_t ack[]{'A',0,4,0,0x78,0x56,0x34,0x12,1,0,0,0};
        CHECK(f.port.uplink.batch(batch.data(),batch.size(),0)==sizeof ack && !std::memcmp(batch.data(),ack,sizeof ack));
        CHECK(f.presenter.close() && !f.image() && !f.frame(2));
        pass("actual decoder and display finish both bands before first frame ACK enqueue");
    }
    {
        Fixture f; CHECK(!f.frame() && !f.port.ackCalls && f.presenter.presentedFrame()==0);
        CHECK(f.presenter.fault()==DesktopPresentationFault::Sequence);
        Fixture other; CHECK(other.image() && other.frame(2)); CHECK(!other.frame(1) && other.port.ackCalls==1);
        pass("no image or repeated decreasing frame never establishes first-frame progress");
    }
    {
        Fixture f; CHECK(f.image() && f.frame(1));
        CHECK(!f.frame(2) && f.port.ackCalls==1 && f.presenter.presentedFrame()==1);
        CHECK(f.presenter.fault()==DesktopPresentationFault::Sequence);
        Fixture next; CHECK(next.image() && next.frame(1)); CHECK(next.image() && next.frame(2));
        CHECK(next.port.ackCalls==2 && next.presenter.presentedFrame()==2);
        pass("each acknowledged delta frame requires newly completed image data since the previous F");
    }
    {
        Fixture f; CHECK(f.image()); f.port.ackAvailable=false;
        CHECK(!f.frame() && f.presenter.fault()==DesktopPresentationFault::Ack && !f.presenter.presentedFrame());
        CHECK(!f.frame(2) && f.port.ackCalls==1);
        Fixture full; CHECK(full.image()); const std::uint8_t ack[]{1,0,0,0};
        for(unsigned i=0;i<16;++i) CHECK(full.port.uplink.enqueue({'A',4,context.session},ack,4,0)==DesktopUplinkResult::Queued);
        CHECK(!full.frame() && full.port.uplink.failed() && !full.presenter.presentedFrame());
        pass("failed essential ACK enqueue is sticky and cannot claim an Active frame");
    }
    {
        Fixture f; f.clock.cancel=true; f.clock.complete=false;
        CHECK(!f.image() && f.presenter.fault()==DesktopPresentationFault::Cancelled && f.panel.retained);
        CHECK(!f.frame() && !f.port.ackCalls);
        f.panel.done=true; CHECK(f.presenter.close() && !f.panel.retained);
        CHECK(f.panel.imageStarts==1 && f.panel.imageEnds==1);
        pass("cancel during actual DMA wait keeps pixels alive until later cleanup fence");
    }
    {
        Fixture f; f.clock.complete=false;
        CHECK(!f.image() && f.presenter.fault()==DesktopPresentationFault::Transfer && f.display.pending());
        CHECK(f.clock.time-0xfffffff0u==2000u && !f.port.ackCalls);
        CHECK(!f.presenter.close() && f.panel.retained);
        f.panel.done=true; CHECK(f.presenter.close() && !f.display.pending());
        CHECK(f.panel.imageStarts==1 && f.panel.imageEnds==1);
        pass("two-second wrap-safe timeout retains DMA bands and permits observed cleanup later");
    }
    {
        Fixture f; CHECK(f.image()); f.port.alive=false;
        CHECK(!f.frame() && f.presenter.fault()==DesktopPresentationFault::Cancelled && !f.port.ackCalls);
        Fixture stale; const std::uint8_t payload[]{1,0,0,0,200,0,0,3,1,1,0};
        CHECK(!stale.presenter.frame({'F',11,context.session+1},payload,sizeof payload) && !stale.port.ackCalls);
        Fixture bad; bad.panel.refuse=true; CHECK(!bad.image() && !bad.port.ackCalls && !bad.panel.retained);
        CHECK(bad.presenter.close());
        CHECK(bad.panel.imageStarts==1 && bad.panel.imageEnds==1);
        pass("late context old-session frames and refused transfer produce no frame ACK");
    }
    {
        Fixture f; CHECK(f.image());f.panel.touchFailure=true;RawTouch raw;
        CHECK(f.display.readTouch(raw)==DisplayResult::Fault && !f.display.pending() && !f.panel.retained);
        CHECK(f.presenter.close() && !f.port.ackCalls);
        Fixture clearing;clearing.clock.complete=false;
        CHECK(clearing.display.present({0,0,32,1},clearing.first.data(),64)==DisplayResult::Ok);
        CHECK(!clearing.presenter.close() && clearing.panel.retained);
        clearing.panel.done=true;CHECK(clearing.presenter.close() && !clearing.display.pending());
        pass("display health failure releases unborrowed bands while direct clearing DMA still requires observed completion");
    }
    {
        Fixture f;f.panel.imageSetupOk=false;
        CHECK(!f.image() && f.presenter.fault()==DesktopPresentationFault::Transfer);
        CHECK(f.panel.imageStarts==1 && !f.panel.submitted && !f.port.ackCalls);
        CHECK(f.presenter.close() && !f.panel.imageEnds);
        pass("refused image window setup cannot borrow output storage or publish a frame");
    }
    {
        Fixture f;auto corrupt=red420;corrupt[0]=0;
        CHECK(!f.presenter.image({'T',static_cast<std::uint16_t>(corrupt.size()+12),context.session},
            {0,0,32,32,static_cast<std::uint32_t>(corrupt.size()),false},corrupt.data(),corrupt.size()));
        CHECK(f.panel.imageStarts==1 && !f.panel.submitted && !f.panel.imageEnds && !f.port.ackCalls);
        CHECK(f.presenter.close() && f.panel.imageEnds==1);
        CHECK(f.display.beginImage({20,20,1,1})==DisplayResult::Ok && f.display.abortImage()==DisplayResult::Ok);
        pass("malformed image closes its untouched window before a new owner can present");
    }
    std::printf("Desktop frame: %u actual codec/display/completion/ACK-boundary scenarios passed.\n",scenarios);
}
