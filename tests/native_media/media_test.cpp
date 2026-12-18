#include "csos/desktop_audio.hpp"
#include "csos/audio_device.hpp"
#include "csos/desktop_outbox.hpp"
#include "fake_idf.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "csos/microphone_trace_device.hpp"
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
#include "esp_app_trace.h"
#endif
#include "freertos/semphr.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <thread>
#include <string>
#include <vector>
#define CHECK(expression) do {if(!(expression)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression);std::exit(1);}}while(false)
using namespace csos;
static std::mutex critical;
static thread_local unsigned criticalDepth=0,mutexDepth=0;
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
static std::atomic<std::int64_t> diagnosticOffset{0};
static std::mutex diagnosticMutex;
static std::string diagnosticOutput;
static std::atomic<unsigned> diagnosticRxWrites{0};
esp_err_t esp_apptrace_write(esp_apptrace_dest_t dest,const void* bytes,std::uint32_t size,std::uint32_t timeout){
    CHECK(dest==ESP_APPTRACE_DEST_JTAG && !timeout && size<640 && !criticalDepth && !mutexDepth);
    {std::lock_guard<std::mutex> hold(diagnosticMutex);diagnosticOutput.append(static_cast<const char*>(bytes),size);}
    if(std::string(static_cast<const char*>(bytes),size).find("[RXGAP]")==0)++diagnosticRxWrites;
    return ESP_FAIL; // A diagnostic refusal must never stop the real worker.
}
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
std::size_t heap_caps_get_free_size(unsigned){CHECK(!criticalDepth && !mutexDepth);return 12345;}
std::size_t heap_caps_get_minimum_free_size(unsigned){CHECK(!criticalDepth && !mutexDepth);return 11111;}
std::size_t heap_caps_get_largest_free_block(unsigned){CHECK(!criticalDepth && !mutexDepth);return 9999;}
unsigned uxTaskGetStackHighWaterMark(void* task){CHECK(!task && !criticalDepth && !mutexDepth);return 321;}
#endif
static thread_local char taskIdentity;
static thread_local bool isAudioThread=false;
static std::thread audioThread;
static std::atomic<unsigned> allocations{0},semaphores{0};
static bool failAllocation=false,failMutex=false,failTask=false;
static std::atomic<bool> delayWorkerGive{false};
void fakeEnter(){CHECK(!criticalDepth);critical.lock();++criticalDepth;}
void fakeExit(){CHECK(criticalDepth==1);--criticalDepth;critical.unlock();}
TaskHandle_t xTaskGetCurrentTaskHandle(){CHECK(!criticalDepth);return &taskIdentity;}
void* heap_caps_malloc(std::size_t n,unsigned caps){CHECK(!criticalDepth && caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));if(failAllocation)return nullptr;auto* p=std::malloc(n);if(p)++allocations;return p;}
void heap_caps_free(void* p){CHECK(!criticalDepth && p && allocations);--allocations;std::free(p);}
struct Semaphore {std::mutex mutex;std::atomic<unsigned> givers{0};};
SemaphoreHandle_t xSemaphoreCreateMutex(){CHECK(!criticalDepth);if(failMutex)return nullptr;++semaphores;return new Semaphore;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t p,TickType_t){CHECK(!criticalDepth && !mutexDepth);p->mutex.lock();++mutexDepth;return pdTRUE;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t p){CHECK(!criticalDepth && mutexDepth==1);++p->givers;--mutexDepth;p->mutex.unlock();if(delayWorkerGive && std::this_thread::get_id()==audioThread.get_id())std::this_thread::sleep_for(std::chrono::milliseconds(10));--p->givers;return pdTRUE;}
void vSemaphoreDelete(SemaphoreHandle_t p){CHECK(!criticalDepth && !mutexDepth && semaphores && p->givers==0);--semaphores;delete p;}
BaseType_t xTaskCreatePinnedToCore(TaskFunction_t entry,const char*,std::uint32_t stack,void* arg,UBaseType_t priority,TaskHandle_t*,int core){
    CHECK(!criticalDepth && !mutexDepth && !audioThread.joinable() && stack==8192 && priority==4 && core==0);
    if(failTask)return 0;
    audioThread=std::thread([=]{isAudioThread=true;entry(arg);});return pdPASS;
}
void vTaskDelete(TaskHandle_t task){CHECK(!task && !criticalDepth && !mutexDepth);}
void vTaskDelay(TickType_t){CHECK(!criticalDepth && !mutexDepth);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
static const auto origin=std::chrono::steady_clock::now();
std::int64_t esp_timer_get_time(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-origin).count()
#if CONFIG_CSOS_RX_EPISODES || CONFIG_CSOS_MEDIA_TELEMETRY
    +diagnosticOffset.load()
#endif
    ;}
struct Device final:AudioDevice {
    std::mutex gate;std::condition_variable changed;
    std::atomic<bool> running{false},capturing{false},failInit{false},failWrite{false},failRead{false},failClose{false};
    std::atomic<unsigned> writes{0},reads{0},closes{0},overflow{0};
    unsigned captureReadBase=0;
    bool blockRead=false,enteredRead=false,releaseRead=false;
    bool blockCaptureWrite=false,blockPlaybackWrite=false,enteredWrite=false,releaseWrite=false;
    AudioBlock last{};
    void outside(){CHECK(!criticalDepth && !mutexDepth);}
    bool initialize()override{outside();running=!failInit;return running;}
    bool capture(bool on)override{outside();if(on)captureReadBase=reads.load();capturing=on;return !failInit;}
    bool write(const AudioBlock& block)override{outside();{std::unique_lock<std::mutex> hold(gate);last=block;if(blockPlaybackWrite || (capturing && blockCaptureWrite)){enteredWrite=true;changed.notify_all();changed.wait(hold,[&]{return releaseWrite;});}}++writes;std::this_thread::sleep_for(std::chrono::milliseconds(2));return !failWrite;}
    bool read(AudioBlock& block)override{
        outside();++reads;std::unique_lock<std::mutex> hold(gate);enteredRead=true;changed.notify_all();
        if(blockRead)changed.wait(hold,[&]{return releaseRead;});
        block.fill(1000);return !failRead;
    }
    bool close()override{outside();++closes;if(failClose)return false;running=capturing=false;return true;}
    std::uint32_t overflows()const override{return overflow;}
    void reset(){CHECK(!running);writes=reads=closes=overflow=0;failInit=failWrite=failRead=failClose=false;blockRead=enteredRead=releaseRead=false;blockCaptureWrite=blockPlaybackWrite=enteredWrite=releaseWrite=false;last.fill(0);}
} device;
namespace csos {AudioDevice& audioDevice(){return device;}}
#if CONFIG_CSOS_MICROPHONE_TRACE
static std::mutex traceObservations;
static std::vector<MicrophoneTraceFields> traceFields;
static std::atomic<bool> traceStartFailure{false},traceCloseBlocked{false},traceRefuse{false};
static std::size_t traces(){std::lock_guard<std::mutex> hold(traceObservations);return traceFields.size();}
namespace csos {
// Replay the audio owner against its capture port; the real capture consumer
// has a separate threaded USB/queue/CRC replay in native_microphone_trace.
bool MicrophoneTraceCapture::begin(bool active){
    CHECK(isAudioThread && !mutexDepth && active && !queue_);
    if(traceStartFailure)return false;
    queue_=reinterpret_cast<QueueHandle_t>(this);running_=true;return true;
}
bool MicrophoneTraceCapture::record(MicrophoneTraceFields fields,
    const std::array<std::int16_t,256>& input,const std::array<std::int16_t,256>& output){
    CHECK(isAudioThread && mutexDepth==1 && queue_ && recording());
    CHECK(input[0]==1000 && output==device.last);
    CHECK(fields.txSample==(device.writes.load()-1)*128);
    CHECK(fields.rxSample==(device.reads.load()-device.captureReadBase-1)*128);
    {std::lock_guard<std::mutex> hold(traceObservations);traceFields.push_back(fields);}
    if(traceRefuse){drops_.fetch_add(1);return false;}return true;
}
bool MicrophoneTraceCapture::close(){
    CHECK(isAudioThread && !mutexDepth);running_=false;
    if(queue_ && traceCloseBlocked)return false;
    queue_=nullptr;return true;
}
}
#endif
constexpr DesktopRecordContext context{0x12345678,63};
DesktopOutboxToken outbound{};
template<class Predicate>void wait(Predicate predicate){const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(3);while(std::chrono::steady_clock::now()<end){if(predicate())return;std::this_thread::sleep_for(std::chrono::milliseconds(1));}CHECK(false);}
bool receive(char kind,const std::uint8_t* bytes,std::size_t size,DesktopRecordContext ctx=context){return receiveDesktopAudio(ctx,{static_cast<std::uint8_t>(kind),static_cast<std::uint16_t>(size),ctx.session},bytes,size);}
struct Record {char kind;std::vector<std::uint8_t> payload;};
std::vector<Record> drain(){
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> bytes{};std::size_t size=0;
    CHECK(takeDesktopBatch(outbound,bytes.data(),bytes.size(),size));
    std::vector<Record> records;
    for(std::size_t at=0;at<size;){const auto n=unsigned(bytes[at+2])|(unsigned(bytes[at+3])<<8);CHECK(at+8+n<=size);records.push_back({char(bytes[at]),{bytes.begin()+at+8,bytes.begin()+at+8+n}});at+=8+n;}
    return records;
}
void fresh(std::uint8_t volume=5,std::uint8_t micDb=0,std::uint8_t outputDb=10){device.reset();rxEpisodeReset();mediaTelemetryReset();CHECK(openDesktopOutbox(context,outbound));CHECK(startDesktopAudio(context,outbound,volume,micDb,outputDb));wait([]{return desktopAudioSnapshot(outbound).healthy;});}
void negotiate(){const std::uint8_t profile[]{5,0xe0,0x2e,0x34,0x12};CHECK(receive('a',profile,sizeof profile));wait([]{return desktopAudioSnapshot(outbound).negotiated;});}
void finish(){CHECK(requestDesktopAudioStop(outbound));wait([]{return !desktopAudioSnapshot(outbound).running;});if(audioThread.joinable())audioThread.join();CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Released);CHECK(closeDesktopOutbox(outbound));CHECK(!allocations && !semaphores);}
unsigned scenarios;
void pass(const char* label){++scenarios;std::printf("PASS %s\n",label);}
int main(){
    CHECK(!allocations && !semaphores && !device.running);
    CHECK(openDesktopOutbox(context,outbound));
    auto foreign=outbound;++foreign.generation;
    CHECK(!startDesktopAudio(context,foreign));
    CHECK(!startDesktopAudio({context.session,31},outbound));
    failAllocation=true;CHECK(!startDesktopAudio(context,outbound));failAllocation=false;
    CHECK(desktopAudioSnapshot(outbound).fault==DesktopAudioFault::Memory && desktopAudioSnapshot(foreign).fault==DesktopAudioFault::None);
    CHECK(allocations==1 && !semaphores);
    failMutex=true;CHECK(!startDesktopAudio(context,outbound));failMutex=false;
    CHECK(desktopAudioSnapshot(outbound).fault==DesktopAudioFault::Memory);
    CHECK(allocations==1 && !semaphores);
    failTask=true;CHECK(!startDesktopAudio(context,outbound));failTask=false;
    CHECK(!desktopAudioSnapshot(outbound).running);
    CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Released);
    CHECK(closeDesktopOutbox(outbound) && !allocations && !semaphores);
    pass("idle, identity and allocation/mutex/task refusal retain checked ownership");
    {
        device.reset();CHECK(openDesktopOutbox(context,outbound));
        CHECK(!startDesktopAudio(context,outbound,11,0,10));
        CHECK(!startDesktopAudio(context,outbound,5,21,10));
        CHECK(!startDesktopAudio(context,outbound,5,0,21));
        CHECK(startDesktopAudio(context,outbound,8,4,5));
        wait([]{return desktopAudioSnapshot(outbound).healthy;});
        const auto state=desktopAudioSnapshot(outbound);
        CHECK(state.volume==8 && state.micDb==4 && state.outputDb==5 && !state.captureWanted && !state.captureActive);
        finish();pass("durable initial levels apply before worker start without restoring capture activation");
    }
    {
        fresh();wait([]{for(const auto& r:drain())if(r.kind=='a')return r.payload==std::vector<std::uint8_t>{5};return false;});
        auto state=desktopAudioSnapshot(outbound);CHECK(state.playbackWanted && !state.captureWanted && !state.negotiated && state.volume==5 && state.micDb==0 && state.outputDb==10 && state.fault==DesktopAudioFault::None);
        const std::uint8_t wrong[]{4,0xe0,0x2e,0x34,0x12};CHECK(receive('a',wrong,5));CHECK(!desktopAudioSnapshot(outbound).negotiated);
        CHECK(!requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));CHECK(desktopAudioSnapshot(outbound).error==1);
        negotiate();wait([]{for(const auto& r:drain())if(r.kind=='U' && r.payload==std::vector<std::uint8_t>{1})return true;return false;});
        std::array<std::uint8_t,242> sound{};sound[0]=240;std::fill(sound.begin()+2,sound.end(),255);
        for(unsigned n=0;n<4;++n)CHECK(receive('S',sound.data(),sound.size()));
        wait([]{std::lock_guard<std::mutex> hold(device.gate);return device.last[0]>0 && device.last[0]==device.last[1];});
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Playback,0));
        wait([]{std::lock_guard<std::mutex> hold(device.gate);return device.last[0]==0;});
        finish();pass("first source negotiation/defaults/real codec playback and independent mute");
    }
    {
        fresh();negotiate();
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Volume,99));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::MicGain,-20));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::OutputGain,-20));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        const auto microphoneByte=[](unsigned expected) {
            wait([=]{
                for(const auto& record:drain())
                    if(record.kind=='m' && std::all_of(record.payload.begin()+8,record.payload.end(),
                        [=](unsigned byte){return byte==expected;}))return true;
                return false;
            });
        };
        // Literal profile5 values for a1000-sample input:178 at0dB,190 at+5dB.
        microphoneByte(178);
        for(unsigned i=0;i<5;++i)CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::MicGain,1));
        microphoneByte(190);
        std::array<std::uint8_t,242> sound{};sound[0]=240;
        std::fill(sound.begin()+2,sound.end(),178); // Decodes to1002 PCM.
        const auto outputSample=[&](int low,int high) {
            unsigned fedAt=~0u;
            for(unsigned i=0;i<4;++i)CHECK(receive('S',sound.data(),sound.size()));
            wait([&]{
                drain();const auto written=device.writes.load();
                if(written!=fedAt){CHECK(receive('S',sound.data(),sound.size()));fedAt=written;}
                std::lock_guard<std::mutex> hold(device.gate);
                return device.last[0]>=low && device.last[0]<=high && device.last[0]==device.last[1];
            });
        };
        outputSample(1002,1002);
        for(unsigned i=0;i<5;++i)CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::OutputGain,1));
        outputSample(1770,1783);microphoneByte(190);
        for(unsigned i=0;i<5;++i)CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::MicGain,-1));
        microphoneByte(178);outputSample(1770,1783);
        for(unsigned i=0;i<5;++i)CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::OutputGain,-1));
        outputSample(1002,1002);microphoneByte(178);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Volume,-5));
        outputSample(501,501);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::OutputGain,10));
        finish();pass("live gain increments/decrements independently change microphone wire and actual I2S output samples");
    }
    {
        fresh();negotiate();CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        wait([]{return desktopAudioSnapshot(outbound).captureActive;});
        const auto epoch=desktopAudioSnapshot(outbound).epoch;CHECK(epoch==1);
        wait([]{for(const auto& r:drain())if(r.kind=='m')return r.payload.size()==128 && r.payload[0]==0x34 && r.payload[1]==0x12 && r.payload[2]==1 && r.payload[3]==0;return false;});
        const std::uint8_t stale[]{0x34,0x12,2,0,2},ready[]{0x34,0x12,1,0,2};
        CHECK(receive('i',stale,5));CHECK(!desktopAudioSnapshot(outbound).hostReady);
        CHECK(receive('i',ready,5));CHECK(desktopAudioSnapshot(outbound).hostReady);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,0));CHECK(!desktopAudioSnapshot(outbound).hostReady);
        CHECK(receive('i',ready,5));CHECK(!desktopAudioSnapshot(outbound).hostReady);
        wait([]{return !desktopAudioSnapshot(outbound).captureActive;});CHECK(!device.capturing && device.running);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));wait([]{return desktopAudioSnapshot(outbound).epoch==2 && desktopAudioSnapshot(outbound).captureActive;});
        const std::uint8_t failed[]{0x34,0x12,2,0,3};CHECK(receive('i',failed,5));CHECK(!desktopAudioSnapshot(outbound).captureWanted && desktopAudioSnapshot(outbound).error==6);
        finish();pass("actual microphone packet assembly/epoch/readiness/mute and host failure");
    }
    {
        fresh();negotiate();{std::lock_guard<std::mutex> hold(device.gate);device.blockRead=true;}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        {std::unique_lock<std::mutex> hold(device.gate);CHECK(device.changed.wait_for(hold,std::chrono::seconds(2),[]{return device.enteredRead;}));}
        drain();CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,0));
        CHECK(!desktopAudioSnapshot(outbound).captureWanted);
        {std::lock_guard<std::mutex> hold(device.gate);device.releaseRead=true;device.changed.notify_all();}
        wait([]{return !desktopAudioSnapshot(outbound).captureActive;});
        for(const auto& r:drain())CHECK(r.kind!='m');
        finish();pass("capture stop during blocked I2S read prevents late block enqueue and preserves TX");
    }
    {
        fresh();negotiate();drain();
        {std::lock_guard<std::mutex> hold(device.gate);device.blockCaptureWrite=true;}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        {std::unique_lock<std::mutex> hold(device.gate);CHECK(device.changed.wait_for(hold,std::chrono::seconds(2),[]{return device.enteredWrite;}));}
        bool announced=false;
        for(const auto& record:drain())if(record.kind=='u' && record.payload==std::vector<std::uint8_t>{0x34,0x12,1,0,1})announced=true;
        CHECK(announced && device.reads==0);
        {std::lock_guard<std::mutex> hold(device.gate);device.releaseWrite=true;device.changed.notify_all();}
        finish();pass("capture start is queued before the first I2S capture block can be sent");
    }
    {
        fresh();negotiate();
        {std::lock_guard<std::mutex> hold(device.gate);device.blockRead=true;}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        {std::unique_lock<std::mutex> hold(device.gate);CHECK(device.changed.wait_for(hold,std::chrono::seconds(2),[]{return device.enteredRead;}));}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,0));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        const std::uint8_t oldReady[]{0x34,0x12,1,0,2},oldFailure[]{0x34,0x12,1,0,3};
        CHECK(receive('i',oldReady,5));CHECK(!desktopAudioSnapshot(outbound).hostReady);
        CHECK(receive('i',oldFailure,5));CHECK(desktopAudioSnapshot(outbound).captureWanted);
        {std::lock_guard<std::mutex> hold(device.gate);device.releaseRead=true;device.changed.notify_all();}
        wait([]{return desktopAudioSnapshot(outbound).epoch==2 && desktopAudioSnapshot(outbound).captureActive;});
        finish();pass("late old readiness/failure cannot change a newly requested capture before hardware restarts");
    }
    {
        fresh();negotiate();CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Volume,99));CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::MicGain,-99));CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::OutputGain,99));
        CHECK(desktopAudioSnapshot(outbound).volume==10 && desktopAudioSnapshot(outbound).micDb==0 && desktopAudioSnapshot(outbound).outputDb==20);
        device.failWrite=true;wait([]{return !desktopAudioSnapshot(outbound).running;});CHECK(desktopAudioSnapshot(outbound).error==8);
        const auto levels=desktopAudioSnapshot(outbound);
        finish();fresh(levels.volume,levels.micDb,levels.outputDb);CHECK(desktopAudioSnapshot(outbound).volume==10 && desktopAudioSnapshot(outbound).outputDb==20 && !desktopAudioSnapshot(outbound).captureWanted);
        finish();pass("level bounds/restored preferences and driver failure without fake readiness");
    }
    {
        fresh();negotiate();CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));wait([]{return desktopAudioSnapshot(outbound).captureActive;});
        device.overflow=1;wait([]{return !desktopAudioSnapshot(outbound).captureWanted;});CHECK(desktopAudioSnapshot(outbound).error==3);
        finish();pass("RX overflow stops current capture and remains distinct from playback underrun");
    }
    {
        fresh();device.failClose=true;CHECK(requestDesktopAudioStop(outbound));wait([]{return !desktopAudioSnapshot(outbound).running;});
        if(audioThread.joinable())audioThread.join();
        CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Fault && allocations==2 && semaphores==1);
        CHECK(!startDesktopAudio(context,outbound));device.failClose=false;
        CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Released && allocations==1 && !semaphores);
        CHECK(closeDesktopOutbox(outbound) && !allocations);
        pass("failed hardware cleanup retains owner and blocks reuse until checked explicit retry");
    }
    {
        fresh();negotiate();drain();
        // Keep the worker away from the outbox until every control slot is full.
        {std::lock_guard<std::mutex> hold(device.gate);device.blockRead=true;}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        {std::unique_lock<std::mutex> hold(device.gate);CHECK(device.changed.wait_for(hold,std::chrono::seconds(2),[]{return device.enteredRead;}));}
        drain();
        for(unsigned n=0;n<16;++n)CHECK(queueDesktopCommand(outbound,'P',nullptr,0,0)==DesktopOutboxResult::Queued);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Playback,0));
        {std::lock_guard<std::mutex> hold(device.gate);device.releaseRead=true;device.changed.notify_all();}
        wait([]{return device.reads>2;});CHECK(desktopAudioSnapshot(outbound).running && desktopAudioSnapshot(outbound).fault==DesktopAudioFault::None);
        unsigned ping=0;for(const auto& record:drain())if(record.kind=='P')++ping;CHECK(ping==16);
        wait([]{for(const auto& record:drain())if(record.kind=='U' && record.payload==std::vector<std::uint8_t>{0})return true;return false;});
        finish();pass("full reliable queue retries audio control without stopping input or growing a queue");
    }
    {
        device.reset();device.failInit=true;CHECK(openDesktopOutbox(context,outbound));CHECK(startDesktopAudio(context,outbound));
        wait([]{return !desktopAudioSnapshot(outbound).running;});CHECK(desktopAudioSnapshot(outbound).error==8 && !desktopAudioSnapshot(outbound).healthy);
        finish();pass("device initialization failure never claims audio readiness and closes all partial owners");
    }
    {
        fresh();delayWorkerGive=true;CHECK(requestDesktopAudioStop(outbound));
        const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while(desktopAudioSnapshot(outbound).running && std::chrono::steady_clock::now()<limit){}
        CHECK(!desktopAudioSnapshot(outbound).running);
        CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Released);
        if(audioThread.joinable())audioThread.join();
        delayWorkerGive=false;
        CHECK(closeDesktopOutbox(outbound) && !allocations && !semaphores);
        pass("quiescence is published after all mutex API calls return, before owner disposal");
    }
#if CONFIG_CSOS_RX_EPISODES
    {
        fresh();std::array<std::uint8_t,242> sound{};sound[0]=240;
        CHECK(receive('S',sound.data(),sound.size())); // Unnegotiated ignored packet cannot prime.
        diagnosticOffset+=200000;negotiate();CHECK(receive('S',sound.data(),sound.size()));
        rxEpisodeAccount({1,2,3,4,5,6,7});diagnosticOffset+=100000;CHECK(receive('S',sound.data(),sound.size()));
        diagnosticOffset+=3100000;
        wait([]{return diagnosticRxWrites.load()>0;});
        {std::lock_guard<std::mutex> hold(diagnosticMutex);
            CHECK(diagnosticOutput.find("slot_sum_us=1 queue_sum_us=2 stream_read_sum_us=3 idle_sum_us=4 ws_poll_sum_us=unknown video_records=5 video_bytes=6 stream_rx_bytes=7 skipped=0\n")!=std::string::npos);}
        CHECK(desktopAudioSnapshot(outbound).running && desktopAudioSnapshot(outbound).healthy);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Playback,0));
        finish();pass("real audio worker consumes one RX episode outside mutex, ignores unnegotiated packets and survives diagnostic refusal");
    }
#endif
#if CONFIG_CSOS_MEDIA_TELEMETRY
    {
        {std::lock_guard<std::mutex> hold(diagnosticMutex);diagnosticOutput.clear();}
        fresh();std::array<std::uint8_t,242> sound{};sound[0]=240;
        // Freeze the consumer before its next independent counter exchange.
        // Packet admission must finish before this test asks for one cut.
        {std::lock_guard<std::mutex> hold(device.gate);device.blockPlaybackWrite=true;}
        {std::unique_lock<std::mutex> hold(device.gate);
            CHECK(device.changed.wait_for(hold,std::chrono::seconds(2),[]{return device.enteredWrite;}));}
        CHECK(receive('S',sound.data(),sound.size())); // Ignored until negotiated.
        negotiate();CHECK(receive('S',sound.data(),sound.size()));diagnosticOffset+=3100000;
        {std::lock_guard<std::mutex> hold(device.gate);device.releaseWrite=true;device.changed.notify_all();}
        wait([]{
            std::lock_guard<std::mutex> hold(diagnosticMutex);
            const auto first=diagnosticOutput.find("received=240 arrival_gap_us=0");
            return first!=std::string::npos && diagnosticOutput.find("[PLAYBACK]",first)!=std::string::npos;
        });
        CHECK(desktopAudioSnapshot(outbound).running && desktopAudioSnapshot(outbound).healthy);
        {std::lock_guard<std::mutex> hold(diagnosticMutex);
            CHECK(diagnosticOutput.find("ws_poll_max_us=unknown ws_data_callbacks=0")!=std::string::npos);
            CHECK(diagnosticOutput.find("stack_bytes=321 ")!=std::string::npos);
            CHECK(diagnosticOutput.find("admitted_samples=240 rejected_samples=0 rejected_packets=0")!=std::string::npos);}
        finish();pass("real audio worker exchanges accepted aggregate media outside mutex and survives every refused output");
    }
#endif
#if CONFIG_CSOS_MICROPHONE_TRACE
    {
        fresh();negotiate();
        CHECK(!desktopAudioSnapshot(outbound).traceWanted && !desktopAudioSnapshot(outbound).traceActive);
        CHECK(!requestDesktopAudio(outbound,DesktopAudioCommand::Trace,1));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        wait([]{return desktopAudioSnapshot(outbound).captureActive;});
        CHECK(traces()==0); // Active microphone alone never starts a diagnostic.
        auto foreign=outbound;++foreign.generation;
        CHECK(!requestDesktopAudio(foreign,DesktopAudioCommand::Trace,1));
        CHECK(!requestDesktopAudio(outbound,DesktopAudioCommand::Trace,2));
        traceStartFailure=true;CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,1));
        wait([]{const auto s=desktopAudioSnapshot(outbound);return !s.traceWanted && s.error==5;});
        CHECK(desktopAudioSnapshot(outbound).captureActive && desktopAudioSnapshot(outbound).healthy);
        traceStartFailure=false;
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::MicGain,20));
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,1));
        wait([]{return desktopAudioSnapshot(outbound).traceActive && traces()>0;});
        {std::lock_guard<std::mutex> hold(traceObservations);
            CHECK(traceFields.front().sequence==0 && traceFields.front().capture==0x10001);
            CHECK(traceFields.front().micDb==20);}
        CHECK(desktopAudioSnapshot(outbound).error==0);
        traceRefuse=true;wait([]{return desktopAudioSnapshot(outbound).traceDrops>0;});traceRefuse=false;
        CHECK(desktopAudioSnapshot(outbound).healthy && desktopAudioSnapshot(outbound).captureActive);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,0));
        const auto stoppedAt=traces();
        wait([]{const auto s=desktopAudioSnapshot(outbound);return !s.captureActive && !s.traceActive && !s.traceStopping;});
        CHECK(!desktopAudioSnapshot(outbound).traceWanted && traces()==stoppedAt);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        wait([]{return desktopAudioSnapshot(outbound).captureActive;});
        CHECK(!desktopAudioSnapshot(outbound).traceWanted && traces()==stoppedAt);
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,1));
        wait([=]{return traces()>stoppedAt;});
        {std::lock_guard<std::mutex> hold(traceObservations);CHECK(traceFields[stoppedAt].capture==0x20002 && !traceFields[stoppedAt].sequence);}
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,0));
        wait([]{const auto s=desktopAudioSnapshot(outbound);return !s.traceActive && !s.traceStopping;});
        const auto restartedAt=traces();CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,1));
        wait([=]{return traces()>restartedAt;});
        {std::lock_guard<std::mutex> hold(traceObservations);CHECK(traceFields[restartedAt].capture==0x30002 && !traceFields[restartedAt].sequence);}
        traceCloseBlocked=true;CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Trace,0));
        wait([]{return desktopAudioSnapshot(outbound).traceStopping;});
        const auto written=device.writes.load();wait([=]{return device.writes.load()>written+2;});
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,0));
        wait([]{return !desktopAudioSnapshot(outbound).captureActive;});
        CHECK(!desktopAudioSnapshot(outbound).traceWanted);
        CHECK(requestDesktopAudioStop(outbound));
        CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Busy);
        traceCloseBlocked=false;wait([]{return !desktopAudioSnapshot(outbound).running;});
        audioThread.join();CHECK(closeDesktopAudio(outbound)==DesktopAudioClose::Released);
        CHECK(closeDesktopOutbox(outbound) && !allocations && !semaphores);
        {std::lock_guard<std::mutex> hold(traceObservations);
            for(std::size_t n=1;n<traceFields.size();++n)
                CHECK(traceFields[n].sequence==(traceFields[n].capture==traceFields[n-1].capture?traceFields[n-1].sequence+1:0));}
        const auto attempts=traces();fresh();negotiate();
        CHECK(requestDesktopAudio(outbound,DesktopAudioCommand::Capture,1));
        wait([]{return desktopAudioSnapshot(outbound).capturePackets>1;});
        CHECK(!desktopAudioSnapshot(outbound).traceWanted && traces()==attempts);finish();
        pass("explicit source AUD6 ownership, token/value/mic guards, raw/reference indices, nonfatal drops, independent stop and retained consumer cleanup");
    }
#endif
    std::printf("Native media: %u actual processor/outbox/thread ownership scenarios passed.\n",scenarios);
}
