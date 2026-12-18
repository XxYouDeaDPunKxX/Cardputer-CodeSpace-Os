#include "csos/desktop_presentation.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/external_devices.hpp"
#include "freertos/task.h"
#include "esp_memory_utils.h"
#include <atomic>
#include <thread>
#include <chrono>
#include <deque>
#include <vector>
#include <fstream>
#include <iterator>
#include <cstring>
#include <cstdlib>
#include <cstdio>
using namespace csos;
std::int64_t esp_timer_get_time();
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL owner line%d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
static const auto epoch=std::chrono::steady_clock::now();
static std::thread task;
static std::atomic<bool> valid{true},hold{false},failTask{false},failBand{false};
static std::atomic<unsigned> allocations{0},acks{0},touchReads{0},imageSubmits{0};
static std::atomic<unsigned> completionWaits{0};
static std::atomic<unsigned> holdAfterImageSubmit{0};
static std::mutex recordsMutex;
static std::deque<DesktopReceivedRecord> records;
static std::vector<std::uint8_t> jpeg;
static std::atomic<bool> leased{false};
alignas(16) static std::uint8_t localBand[10240];
static std::atomic<unsigned> localBandSubmits{0},allocatedBandSubmits{0};
struct Panel final:DisplayPort {
    std::atomic<bool> pending{false};
    const std::uint8_t* borrowed=nullptr;
    std::vector<std::uint8_t> copied;
    bool initialize() override{return true;}
    bool beginImage(PixelRegion) override {CHECK(!pending);return true;}
    void endImage() override {CHECK(!pending);}
    bool submit(PixelRegion r,const std::uint8_t* bytes,std::size_t n) override {
        CHECK(!pending);borrowed=bytes;copied.assign(bytes,bytes+n);
        if(r.width==32){++imageSubmits;if(bytes==localBand)++localBandSubmits;else ++allocatedBandSubmits;}
        pending=true;return true;
    }
    bool completed() override {
        CHECK(pending);if(hold || (holdAfterImageSubmit && imageSubmits>=holdAfterImageSubmit))return false;
        CHECK(std::memcmp(borrowed,copied.data(),copied.size())==0);
        pending=false;return true;
    }
    bool waitCompletion() override {
        ++completionWaits;
        if(completed())return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return completed();
    }
    bool readTouch(RawTouch& out) override {CHECK(!pending);++touchReads;out={true,200,300,600,true};return true;}
    bool setBrightness(std::uint8_t) override {return true;}
    bool close() override {CHECK(!pending);return true;}
} panel;
static ExternalDisplay display(panel);
namespace csos {
ExternalDisplay& externalDisplay(){return display;}
bool desktopSessionCurrent(SessionToken){return valid;}
DesktopOutboxResult queueDesktopCommand(DesktopOutboxToken,std::uint8_t kind,const std::uint8_t*,std::size_t,std::uint32_t) {
    if(kind=='A'){CHECK(!panel.pending);++acks;}return DesktopOutboxResult::Queued;
}
bool takeDesktopRecord(DesktopReceivedRecord& out) {
    std::lock_guard<std::mutex> lock(recordsMutex);
    if(records.empty())return false;
    out=records.front();records.pop_front();return true;
}
const std::uint8_t* desktopImageBytes(const DesktopImageLease&,std::size_t& size){size=jpeg.size();leased=true;return jpeg.data();}
bool releaseDesktopImage(const DesktopImageLease&){CHECK(leased && !panel.pending);leased=false;return true;}
}
void* heap_caps_malloc(std::size_t n,unsigned){CHECK(n==10240);if(failBand)return nullptr;++allocations;return std::malloc(n);}
void* heap_caps_aligned_alloc(std::size_t alignment,std::size_t n,unsigned caps){CHECK(alignment==16);auto* p=heap_caps_malloc(n,caps);CHECK(!(reinterpret_cast<std::uintptr_t>(p)&15));return p;}
void heap_caps_free(void* p){CHECK(p && p!=localBand && !panel.pending);--allocations;std::free(p);}
std::int64_t esp_timer_get_time(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-epoch).count();}
void vTaskDelay(TickType_t ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
void vTaskDelete(TaskHandle_t){}
int xTaskCreatePinnedToCore(void(*fn)(void*),const char*,unsigned stack,void* arg,unsigned priority,void**,int core) {
    CHECK(stack==4096 && priority==1 && core==1 && !task.joinable());
    if(failTask)return 0;
    task=std::thread(fn,arg);return pdPASS;
}
static PresentationSnapshot await(SessionToken token,PresentationPhase phase) {
    for(unsigned i=0;i<4000;++i){auto s=desktopPresentationSnapshot(token);if(s.phase==phase)return s;vTaskDelay(1);}
    CHECK(false);return {};
}
static void addImage(std::uint32_t frame,bool finish=true) {
    DesktopReceivedRecord image;image.header={'T',std::uint16_t(jpeg.size()+12),7};
    image.image={0,0,32,32,std::uint32_t(jpeg.size()),false};image.lease.bytes=reinterpret_cast<std::uint8_t*>(1);
    DesktopReceivedRecord done;done.header={'F',11,7};done.small[0]=std::uint8_t(frame);done.small[4]=100;done.small[7]=1;done.small[9]=1;
    std::lock_guard<std::mutex> lock(recordsMutex);records.push_back(image);if(finish)records.push_back(done);
}
int main(int argc,char** argv) {
    CHECK(argc==2);std::ifstream input(argv[1],std::ios::binary);jpeg.assign(std::istreambuf_iterator<char>(input),{});CHECK(!jpeg.empty());
    CHECK(display.initialize()==DisplayResult::Ok);
    PresentationJob job;job.token={1,1};job.context={7,31};job.outbox={7,1};
    job.borrowedBand={localBand,sizeof localBand};
    auto invalid=job;invalid.borrowedBand={};CHECK(!startDesktopPresentation(invalid));
    invalid=job;invalid.borrowedBand.bytes=localBand+1;CHECK(!startDesktopPresentation(invalid));
    invalid=job;invalid.borrowedBand.capacity=10239;CHECK(!startDesktopPresentation(invalid));
    fakeMemory::dmaCapable=false;CHECK(!startDesktopPresentation(job));fakeMemory::dmaCapable=true;
    CHECK(display.present({0,0,320,16},localBand,sizeof localBand)==DisplayResult::Ok);
    CHECK(!startDesktopPresentation(job) && !allocations);
    CHECK(display.pollCompletion()==DisplayResult::Ok);
    CHECK(startDesktopPresentation(job));CHECK(!startDesktopPresentation(job));
    CHECK(desktopPresentationSnapshot({2,1}).phase==PresentationPhase::Idle);
    CHECK(!stopDesktopPresentation({2,1}));
    await(job.token,PresentationPhase::Active);CHECK(allocations==1);
    hold=true;addImage(1);
    for(unsigned i=0;i<1000 && !imageSubmits;++i)vTaskDelay(1);
    CHECK(imageSubmits && leased && panel.pending && !acks);
    // Real native task is inside the decoder/DMA fence. App-side mailbox and
    // independent work must remain responsive, without touching SPI2 or joining.
    unsigned localProgress=0;
    for(unsigned i=0;i<50;++i){CHECK(desktopPresentationSnapshot(job.token).frame==0);++localProgress;vTaskDelay(1);}
    CHECK(localProgress==50 && !acks && allocations==1);
    hold=false;
    for(unsigned i=0;i<1000 && !desktopPresentationSnapshot(job.token).frame;++i)vTaskDelay(1);
    auto s=desktopPresentationSnapshot(job.token);CHECK(s.frame==1 && s.frames==1 && acks==1 && !leased);
    CHECK(localBandSubmits && allocatedBandSubmits);
    CHECK(configureDesktopPresentation(job.token,{true}));
    for(unsigned i=0;i<1000 && !desktopPresentationSnapshot(job.token).touchSequence;++i)vTaskDelay(1);
    s=desktopPresentationSnapshot(job.token);CHECK(s.touchSequence && s.touchFrame==1 && s.touch.pressed && touchReads);
    const auto sampleSubmits=imageSubmits.load();hold=true;addImage(2,false);
    for(unsigned i=0;i<1000 && imageSubmits==sampleSubmits;++i)vTaskDelay(1);
    CHECK(imageSubmits>sampleSubmits && panel.pending);
    const auto priorTouch=desktopPresentationSnapshot(job.token).touchSequence;
    vTaskDelay(50);const auto releasedAt=std::uint32_t(esp_timer_get_time()/1000);
    // RT-02: complete the first band but hold the next one. Touch must be
    // sampled AND published at that safe boundary, before the whole image
    // finishes. Nothing may read touch while the second DMA is borrowed.
    holdAfterImageSubmit=sampleSubmits+2;hold=false;
    for(unsigned i=0;i<1000 && (imageSubmits<sampleSubmits+2 || !panel.pending);++i)vTaskDelay(1);
    CHECK(panel.pending && imageSubmits==sampleSubmits+2);
    s=desktopPresentationSnapshot(job.token);
    CHECK(s.touchSequence!=priorTouch && s.touchAt>=releasedAt && s.touchFrame==1);
    const auto boundaryReads=touchReads.load();vTaskDelay(30);
    CHECK(panel.pending && touchReads==boundaryReads && acks==1);
    holdAfterImageSubmit=0;
    for(unsigned i=0;i<1000 && desktopPresentationSnapshot(job.token).touchSequence==priorTouch;++i)vTaskDelay(1);
    s=desktopPresentationSnapshot(job.token);CHECK(s.touchSequence!=priorTouch && s.touchAt>=releasedAt && s.touchFrame==1);
    CHECK(stopDesktopPresentation(job.token));await(job.token,PresentationPhase::Released);task.join();CHECK(!allocations && !panel.pending);
    // New generation, cancel during a borrowed transfer: no early ACK/reuse.
    job.token.attempt=2;CHECK(startDesktopPresentation(job));await(job.token,PresentationPhase::Active);
    const auto priorSubmits=imageSubmits.load();hold=true;addImage(2);
    for(unsigned i=0;i<1000 && imageSubmits==priorSubmits;++i)vTaskDelay(1);
    CHECK(imageSubmits>priorSubmits && panel.pending);CHECK(stopDesktopPresentation(job.token));
    vTaskDelay(30);CHECK(desktopPresentationSnapshot(job.token).phase!=PresentationPhase::Released && allocations==1 && acks==1);
    CHECK(!startDesktopPresentation(job));
    hold=false;await(job.token,PresentationPhase::Released);task.join();CHECK(!allocations && !leased && acks==1);
    // The real session deletes its inbox on close. Discard the cancelled
    // generation's unconsumed frame record in this controlled inbox too.
    {std::lock_guard<std::mutex> lock(recordsMutex);records.clear();}
    failTask=true;job.token.attempt=3;CHECK(!startDesktopPresentation(job));
    s=desktopPresentationSnapshot(job.token);CHECK(s.phase==PresentationPhase::Released && s.fault==PresentationFault::Memory && !allocations);
    failTask=false;failBand=true;job.token.attempt=4;CHECK(startDesktopPresentation(job));
    s=await(job.token,PresentationPhase::Released);task.join();
    CHECK(s.fault==PresentationFault::Memory && !allocations && !panel.pending);
    failBand=false;job.token.attempt=5;CHECK(startDesktopPresentation(job));
    await(job.token,PresentationPhase::Active);CHECK(allocations==1);
    CHECK(stopDesktopPresentation(job.token));await(job.token,PresentationPhase::Released);task.join();
    CHECK(!allocations && !panel.pending);
    CHECK(display.close()==DisplayResult::Ok);
    CHECK(completionWaits>0);
    std::puts("PASS real presentation task: borrowed/owned DMA bands, invalid loans, blocked decode/local progress, ACK/touch identity, cancellation/DMA lifetime, generations and task/band refusal");
}
