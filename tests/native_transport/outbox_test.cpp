#include "csos/desktop_outbox.hpp"
#include "csos/input_telemetry_device.hpp"
#include "fake_idf.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static TaskHandle_t task=reinterpret_cast<void*>(1);
static unsigned depth=0,allocations=0,allocationCalls=0;
static bool failAllocation=false;
static std::int64_t clockUs=0,clockAfterEnter=0;
std::int64_t esp_timer_get_time() { CHECK(depth==1); return clockUs; }
#if CONFIG_CSOS_INPUT_TELEMETRY
static std::array<std::uint8_t,64> observedKinds{};static unsigned observedCount;
namespace csos {
void inputTelemetryControlQueued(std::uint8_t kind){CHECK(depth==1 && observedCount<observedKinds.size());observedKinds[observedCount++]=kind;}
}
#endif
void fakeEnter() { ++depth; CHECK(depth==1); if(clockAfterEnter){clockUs=clockAfterEnter;clockAfterEnter=0;} }
void fakeExit() { CHECK(depth==1); --depth; }
TaskHandle_t xTaskGetCurrentTaskHandle() { CHECK(!depth); return task; }
void* heap_caps_malloc(std::size_t size,unsigned caps) {
    CHECK(!depth && size==sizeof(DesktopUplink) && caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)); ++allocationCalls;
    if(failAllocation) return nullptr;
    ++allocations; return std::malloc(size);
}
void heap_caps_free(void* data) { CHECK(!depth && data && allocations); --allocations; std::free(data); }
constexpr DesktopRecordContext context{0x12345678,127};
unsigned scenarios;
void pass(const char* name) { ++scenarios; std::printf("PASS %s\n",name); }
int main() {
    DesktopOutboxToken token{},other{}; std::size_t size=999;
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> output{};
    const std::uint8_t ack[]{1,0,0,0},motion[]{1,0,0,0},off[]{0};
    CHECK(!openDesktopOutbox({0,127},token) && !token.generation && !allocationCalls);
    task=nullptr; CHECK(!openDesktopOutbox(context,token) && !allocationCalls); task=reinterpret_cast<void*>(1);
    failAllocation=true; CHECK(!openDesktopOutbox(context,token) && !token.generation && !allocations);
    failAllocation=false; CHECK(openDesktopOutbox(context,token) && token.session==context.session && token.generation && allocations==1);
    CHECK(!openDesktopOutbox(context,other) && !other.generation && allocations==1);
    pass("outbox validates and allocates one attempt outside critical sections with checked failure cleanup");
    {
        std::array<std::uint8_t,128> mic{};mic[0]=mic[2]=1;
        CHECK(queueDesktopCommand(token,'m',mic.data(),mic.size(),99)==DesktopOutboxResult::Queued);
        mic[4]=1;
        CHECK(queueDesktopCommand(token,'m',mic.data(),mic.size(),101)==DesktopOutboxResult::Queued);
        clockUs=100000;clockAfterEnter=101000;
        CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && size==272);
        CHECK(output[12]==0 && output[148]==1);
        CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && !size);
        pass("outbox samples time after exclusion so concurrent fresh capture cannot expire");
    }
    task=reinterpret_cast<void*>(2); std::uint8_t key[]{1,'a'};
    CHECK(queueDesktopCommand(token,'K',key,2,0)==DesktopOutboxResult::Queued); key[1]='z';
    CHECK(!takeDesktopBatch(token,output.data(),output.size(),size) && !size);
    CHECK(!closeDesktopOutbox(token) && allocations==1);
    task=reinterpret_cast<void*>(1);
    CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && size==10 && output[9]=='a');
    CHECK(queueDesktopCommand(token,'U',off,1,0)==DesktopOutboxResult::Queued);
    CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && size==9);
    pass("producer copies never grant stream-drain or close ownership to another task");
    other=token; ++other.generation;
    CHECK(queueDesktopCommand(other,'A',ack,4,0)==DesktopOutboxResult::Closed);
    CHECK(!takeDesktopBatch(other,output.data(),output.size(),size) && !size && !clearDesktopMicrophone(other));
    for(unsigned i=0;i<12;++i) CHECK(queueDesktopCommand(token,'M',motion,4,0)==DesktopOutboxResult::Queued);
    task=reinterpret_cast<void*>(2); CHECK(queueDesktopCommand(token,'M',motion,4,0)==DesktopOutboxResult::Busy);
    for(unsigned i=0;i<4;++i) CHECK(queueDesktopCommand(token,'A',ack,4,0)==DesktopOutboxResult::Queued);
    CHECK(queueDesktopCommand(token,'U',off,1,0)==DesktopOutboxResult::Busy);
    task=reinterpret_cast<void*>(1); CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && size==192);
    pass("locked policy preserves reserved slots across producers and rejects foreign generations");
    std::array<std::uint8_t,128> mic{}; mic[0]=mic[2]=1;
    task=reinterpret_cast<void*>(2); CHECK(queueDesktopCommand(token,'m',mic.data(),mic.size(),0)==DesktopOutboxResult::Queued);
    CHECK(clearDesktopMicrophone(token)); task=reinterpret_cast<void*>(1);
    CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && !size);
    CHECK(queueDesktopCommand(token,'A',ack,4,20)==DesktopOutboxResult::Queued);
    CHECK(!takeDesktopBatch(token,output.data(),output.size()-1,size) && !size);
    CHECK(takeDesktopBatch(token,output.data(),output.size(),size) && size==12);
    pass("clear and failed output capacity cannot leak microphone samples or lose queued ACKs");
    for(unsigned i=0;i<16;++i) CHECK(queueDesktopCommand(token,'A',ack,4,0)==DesktopOutboxResult::Queued);
    CHECK(queueDesktopCommand(token,'A',ack,4,0)==DesktopOutboxResult::Fault);
    CHECK(!takeDesktopBatch(token,output.data(),output.size(),size) && !size);
    CHECK(closeDesktopOutbox(token) && !allocations);
    CHECK(queueDesktopCommand(token,'P',nullptr,0,0)==DesktopOutboxResult::Closed);
    CHECK(openDesktopOutbox(context,other) && other.generation>token.generation);
    CHECK(!closeDesktopOutbox(token) && queueDesktopCommand(token,'A',ack,4,0)==DesktopOutboxResult::Closed);
    CHECK(queueDesktopCommand(other,'A',ack,4,0)==DesktopOutboxResult::Queued);
    task=reinterpret_cast<void*>(2); CHECK(!sealDesktopOutbox(other)); task=reinterpret_cast<void*>(1);
    CHECK(sealDesktopOutbox(other));
    CHECK(queueDesktopCommand(other,'A',ack,4,0)==DesktopOutboxResult::Closed);
    CHECK(takeDesktopBatch(other,output.data(),output.size(),size) && size==12);
    CHECK(closeDesktopOutbox(other) && !allocations && !depth);
    CHECK(openDesktopOutbox(context,token));
    CHECK(queueDesktopCommand(token,'A',ack,4,0)==DesktopOutboxResult::Queued);
    CHECK(closeDesktopOutbox(token) && !allocations);
    pass("fatal attempt closes cleanly and same-session reopen cannot replay old token or queued bytes");
#if CONFIG_CSOS_INPUT_TELEMETRY
    CHECK(observedCount==40 && std::count(observedKinds.begin(),observedKinds.begin()+observedCount,'m')==3);
    CHECK(std::count(observedKinds.begin(),observedKinds.begin()+observedCount,'U')==1);
    CHECK(std::count(observedKinds.begin(),observedKinds.begin()+observedCount,'M')==12);
#endif
    std::printf("Native outbox: %u actual queue/attempt/owner replay scenarios passed (simulated SDK I/O).\n",scenarios);
}
