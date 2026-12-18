#include "csos/desktop_frame.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/desktop_outbox.hpp"
#include "fake_idf.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <vector>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static TaskHandle_t task=reinterpret_cast<void*>(1);
static unsigned depth=0,allocations=0;
void fakeEnter() { ++depth; }
void fakeExit() { CHECK(depth); --depth; }
std::int64_t esp_timer_get_time() { CHECK(depth==1); return 0; }
TaskHandle_t xTaskGetCurrentTaskHandle() { CHECK(!depth); return task; }
void* heap_caps_malloc(std::size_t size,unsigned caps) {
    CHECK(!depth && (size==8192 || size==sizeof(DesktopUplink)) && caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
    ++allocations; return std::malloc(size);
}
void heap_caps_free(void* bytes) { CHECK(!depth && bytes && allocations); --allocations; std::free(bytes); }
struct Queue { unsigned capacity,size; std::deque<std::vector<std::uint8_t>> items; };
QueueHandle_t xQueueCreate(unsigned count,unsigned size) { CHECK(!depth && count==8); return new Queue{count,size,{}}; }
void vQueueDelete(QueueHandle_t queue) { CHECK(!depth); delete queue; }
int xQueueSend(QueueHandle_t queue,const void* bytes,TickType_t wait) {
    CHECK(!depth && !wait); if(queue->items.size()==queue->capacity) return 0;
    const auto* data=static_cast<const std::uint8_t*>(bytes); queue->items.emplace_back(data,data+queue->size); return pdTRUE;
}
int xQueueReceive(QueueHandle_t queue,void* bytes,TickType_t wait) {
    CHECK(!depth && !wait); if(queue->items.empty()) return 0;
    std::memcpy(bytes,queue->items.front().data(),queue->size); queue->items.pop_front(); return pdTRUE;
}
struct Panel final : DisplayPort {
    std::array<std::uint8_t,320*240> coverage{}; // simulated panel GRAM, test only
    std::vector<std::uint8_t> saved,expectedPixels;
    const std::uint8_t* retained=nullptr;
    bool solid=false,lossless=false;unsigned windows=0;
    bool initialize() override { return true; }
    bool beginImage(PixelRegion) override { CHECK(!retained);++windows;return true; }
    void endImage() override { CHECK(!retained); }
    bool submit(PixelRegion region,const std::uint8_t* bytes,std::size_t size) override {
        CHECK(!retained && size==std::size_t(region.width)*region.height*2);
        retained=bytes; saved.assign(bytes,bytes+size);
        for(int y=0;y<region.height;++y) for(int x=0;x<region.width;++x) {
            CHECK(++coverage[(region.y+y)*320+region.x+x]==1);
            if(!expectedPixels.empty()) {
                const auto source=((region.y+y)*320+region.x+x)*2;
                const auto local=(y*region.width+x)*2;
                CHECK(bytes[local]==expectedPixels[source] && bytes[local+1]==expectedPixels[source+1]);
            }
            if(solid) {
                const auto at=(y*region.width+x)*2;
                const auto word=std::uint16_t(bytes[at])<<8 | bytes[at+1];
                CHECK((word&0x7e0)>=0x780 && (word&0xf800)<=0x800 && (word&31)<=2);
                if(lossless)CHECK(word==0x07e0);
            }
        }
        return true;
    }
    bool completed() override { CHECK(retained && !std::memcmp(retained,saved.data(),saved.size())); retained=nullptr; return true; }
    bool readTouch(RawTouch&) override { return false; }
    bool close() override { return !retained; }
};
struct Frames final : DesktopFramePort {
    DesktopOutboxToken outbox;
    ExternalDisplay& display;
    Frames(DesktopOutboxToken token,ExternalDisplay& panel):outbox(token),display(panel) {}
    bool current() override { return true; }
    void service() override {CHECK(!display.pending());}
    bool acknowledge(std::uint32_t session,std::uint32_t frame) override {
        CHECK(!display.pending() && session==outbox.session);
        const std::uint8_t bytes[]{static_cast<std::uint8_t>(frame),static_cast<std::uint8_t>(frame>>8),
            static_cast<std::uint8_t>(frame>>16),static_cast<std::uint8_t>(frame>>24)};
        return queueDesktopCommand(outbox,'A',bytes,4,0)==DesktopOutboxResult::Queued;
    }
};
static std::uint32_t now=0;
int main(int argc,char** argv) {
    CHECK(argc==4 || argc==5 || argc==6); const auto expected=argc>=5?std::strtoul(argv[4],nullptr,10):1;
    CHECK(expected>0 && expected<=0xffffffffUL); const DesktopRecordContext context{0x12345678,std::strstr(argv[3],"pair")?447u:std::strstr(argv[3],"packed")?275u:std::strstr(argv[3],"lossless")?19u:3u};
    CHECK(openDesktopInbox(context)); DesktopOutboxToken outbox; CHECK(openDesktopOutbox(context,outbox));
    if(std::strstr(argv[3],"pair")) {
        std::uint64_t grant=0;CHECK(prepareDesktopImageGrant(context,grant) && grant==2);
    }
    Panel panel;panel.lossless=!std::strcmp(argv[3],"lossless");panel.solid=panel.lossless || std::strstr(argv[3],"solid");ExternalDisplay display(panel);
    CHECK(display.initialize()==DisplayResult::Ok); Frames frames(outbox,display);
    alignas(4) std::array<std::uint8_t,10240> first{},second{};
    DesktopPresentationClock clock{[](void*) { return now; },[](void*) { ++now; },nullptr};
    DesktopFramePresenter presenter(context,display,{first.data(),first.size()},{second.data(),second.size()},frames,clock);
    auto consume=[&] {
        task=reinterpret_cast<void*>(2); DesktopReceivedRecord record;
        while(takeDesktopRecord(record)) {
            if(record.lease.bytes) {
                if(panel.lossless)CHECK(record.image.lossless);
                std::size_t size=0; const auto* bytes=desktopImageBytes(record.lease,size);
                CHECK(presenter.image(record.header,record.image,bytes,size)); CHECK(releaseDesktopImage(record.lease));
            } else CHECK(record.header.kind=='F' && presenter.frame(record.header,record.small.data(),record.header.size));
        }
        task=reinterpret_cast<void*>(1);
    };
    if(std::strstr(argv[3],"packed") && !std::strstr(argv[3],"malformed")) {
        std::string path=argv[1];path=path.substr(0,path.find_last_of('.'))+".expected.rgb565";
        std::ifstream pixels(path,std::ios::binary);
        panel.expectedPixels.assign(std::istreambuf_iterator<char>(pixels),{});
        CHECK(panel.expectedPixels.size()==320*240*2);
    }
    DesktopReceiver receiver(context,nativeDesktopReceivePort());
    std::ifstream input(argv[1],std::ios::binary); CHECK(input.good()); std::array<std::uint8_t,1024> bytes{};
    if(std::strstr(argv[3],"malformed")) {
        std::vector<std::uint8_t> bad((std::istreambuf_iterator<char>(input)),{});
        const auto progress=receiver.push(bad.data(),bad.size(),now++);
        CHECK(progress.status==DesktopReceiveStatus::Failed && progress.fault==DesktopReceiveFault::Protocol);
        for(auto covered:panel.coverage)CHECK(covered==0);
        CHECK(panel.windows==0 && presenter.close());
        CHECK(closeDesktopInbox()==DesktopInboxResult::Ok && closeDesktopOutbox(outbox) && !allocations);
        std::puts("PASS malformed packed payload discarded before drawing; encoded lease and all allocations released");
        return 0;
    }
    if(std::strstr(argv[3],"pair")) {
        std::vector<std::uint8_t> batch((std::istreambuf_iterator<char>(input)),{});
        const auto result=receiver.push(batch.data(),batch.size(),now++);
        CHECK(result.status!=DesktopReceiveStatus::Failed && result.consumed==batch.size());
        consume();
    } else {
    while(input.read(reinterpret_cast<char*>(bytes.data()),bytes.size()) || input.gcount()) {
        const auto size=static_cast<std::size_t>(input.gcount()); std::size_t position=0;
        while(position<size) {
            const auto result=receiver.push(bytes.data()+position,size-position,now++); position+=result.consumed;
            CHECK(result.status!=DesktopReceiveStatus::Failed); consume();
        }
    }
    }
    CHECK(receiver.end(now).status==DesktopReceiveStatus::Ended); consume();
    CHECK(presenter.presentedFrame()==expected && presenter.close() && !panel.retained);
    std::array<std::uint8_t,320*240> expectedCoverage{};
    if(argc==6) {
        std::ifstream mask(argv[5],std::ios::binary); CHECK(mask.good());
        mask.read(reinterpret_cast<char*>(expectedCoverage.data()),expectedCoverage.size());
        CHECK(mask.gcount()==static_cast<std::streamsize>(expectedCoverage.size()) && mask.peek()==EOF);
        for(const auto covered:expectedCoverage)CHECK(covered<=1);
    } else for(unsigned y=0;y<240;++y)for(unsigned x=0;x<320;++x)
        expectedCoverage[y*320+x]=!std::strcmp(argv[3],"regional")?(x<32 || x>=288):1;
    CHECK(panel.coverage==expectedCoverage);
    if(std::strstr(argv[3],"packed"))CHECK(panel.windows==(std::strstr(argv[3],"pair")?2u:1u));
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> ack{}; std::size_t size=0;
    CHECK(takeDesktopBatch(outbox,ack.data(),ack.size(),size) && size==12);
    std::ofstream output(argv[2],std::ios::binary); output.write(reinterpret_cast<const char*>(ack.data()),size); CHECK(output.good());
    CHECK(closeDesktopInbox()==DesktopInboxResult::Ok && closeDesktopOutbox(outbox) && !allocations);
    std::printf("PASS actual host image records to native slots/decoder/display/completed frame/ACK batch (%s)\n",argv[3]);
}
