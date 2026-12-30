#include "csos/input_telemetry.hpp"
#include "csos/audio_signal.hpp"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL line%d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
struct Sink {
    std::string text;unsigned calls=0;bool accepted=false;
    static bool write(void* owner,const char* data,std::size_t size){
        auto& self=*static_cast<Sink*>(owner);CHECK(size && size<320);self.text.append(data,size);++self.calls;return self.accepted;
    }
    InputTelemetryOutput output(){return {this,write};}
};
constexpr DesktopRecordContext context{0x12345678,63};
static void record(std::vector<std::uint8_t>& batch,std::uint8_t kind,std::initializer_list<std::uint8_t> payload){
    std::array<std::uint8_t,8> header;CHECK(makeDesktopRecordHeader(kind,payload.size(),DesktopRecordDirection::ToHost,context,header));
    batch.insert(batch.end(),header.begin(),header.end());batch.insert(batch.end(),payload);
}
int main(){
    InputTelemetry telemetry;Sink sink;
    CHECK(!telemetry.statusDue(9999) && telemetry.statusDue(10000) && !telemetry.statusDue(10000));
    CHECK(!telemetry.sessionDue(100000));telemetry.keyboardChange(1,1,RemoteMode::Type,sink.output());
    CHECK(!sink.calls && !telemetry.counts().keypadChanges);
    telemetry.beginSession(0xfffffff0u);CHECK(!telemetry.sessionDue(983) && telemetry.sessionDue(984));
    CHECK(!telemetry.sessionDue(984) && !telemetry.sessionDue(1983) && telemetry.sessionDue(1984));
    telemetry.keyboardChange(7,2,RemoteMode::Control,sink.output());
    CHECK(sink.text=="[CSOS] keypad_change=1 pressed_count=2 native_mode=CONTROL irq=unknown ms=7\n");
    telemetry.keyboardChange(8,57,RemoteMode::Type,sink.output());CHECK(sink.calls==1);
    telemetry.touchSample();telemetry.touchReadFault();telemetry.touchQueued(8,7,12,34,1,sink.output());
    CHECK(sink.text.find("[CSOS] direct_click button=1 pixel=12,34 displayed_frame=7 ms=8\n")!=std::string::npos);
    telemetry.touchQueued(9,0,1,2,0,sink.output());telemetry.touchQueued(9,7,320,2,0,sink.output());
    telemetry.touchQueued(9,7,1,240,0,sink.output());telemetry.touchQueued(9,7,1,2,2,sink.output());CHECK(sink.calls==2);
    std::vector<std::uint8_t> batch;record(batch,'A',{1,0,0,0});record(batch,'P',{});
    constexpr auto micBytes=8+AudioProfile::MicrophoneSamples;
    std::array<std::uint8_t,8> micHeader;CHECK(makeDesktopRecordHeader('m',micBytes,DesktopRecordDirection::ToHost,context,micHeader));
    batch.insert(batch.end(),micHeader.begin(),micHeader.end());const auto at=batch.size();batch.resize(at+micBytes);batch[at]=batch[at+2]=1;
    telemetry.controlQueued('A');telemetry.controlQueued('P');telemetry.controlQueued('m');
    telemetry.controlSubmitted(context,batch.data(),batch.size(),false);CHECK(!telemetry.txCounts().submitted);
    telemetry.controlSubmitted(context,batch.data(),batch.size(),true);CHECK(telemetry.txCounts().submitted==2);
    for(unsigned size=1;size<batch.size();++size){
        // Prefixes ending exactly after A or P are complete valid batches.
        if(size==12 || size==20)continue;
        telemetry.controlSubmitted(context,batch.data(),size,true);
    }
    CHECK(telemetry.txCounts().submitted==2);
    auto invalid=batch;invalid[1]=1;telemetry.controlSubmitted(context,invalid.data(),invalid.size(),true);
    telemetry.controlSubmitted({context.session+1,63},batch.data(),batch.size(),true);
    invalid.resize(1401);telemetry.controlSubmitted(context,invalid.data(),invalid.size(),true);CHECK(telemetry.txCounts().submitted==2);
    DeviceResourceSnapshot memory;memory.available=memory.detailedAvailable=true;
    memory.cpuPercent=0;memory.freeInternalBytes=0;memory.minimumInternalBytes=0;memory.largestInternalBytes=0;
    sink.text.clear();telemetry.emitSession(11,17,memory,RemoteMode::Type,{8,9,0},sink.output());
    CHECK(sink.text.find("[CSOS] session fps=17 heap=0 min=0 largest=0 touch_samples=1 touch_queued=1 touch_read_faults=1 ms=11\n")!=std::string::npos);
    CHECK(sink.text.find("keypad_changes=1 native_mode=TYPE i2c_sda=8 i2c_scl=9 irq=unknown tca_pending=unknown control_queued=2 control_submitted=2 tca_overflow=unknown keypad_fault=0 ms=11\n")!=std::string::npos);
    sink.text.clear();telemetry.emitStatus(10000,memory,0,0,RemoteMode::Control,sink.output());
    CHECK(sink.text=="[CSOS] status cpu=0 battery=0 rssi=0 heap=0 native_mode=CONTROL uptime_ms=10000\n");
    sink.text.clear();telemetry.emitSession(12,0,{},RemoteMode(255),{},sink.output());
    CHECK(sink.text.find("heap=unknown min=unknown largest=unknown")!=std::string::npos);
    CHECK(sink.text.find("native_mode=UNKNOWN i2c_sda=unknown i2c_scl=unknown")!=std::string::npos);
    telemetry.endSession();const auto calls=sink.calls;telemetry.keyboardChange(13,1,RemoteMode::Type,sink.output());
    telemetry.touchSample();telemetry.touchReadFault();telemetry.touchQueued(13,7,1,2,0,sink.output());
    telemetry.emitSession(13,0,{},RemoteMode::Type,{},sink.output());CHECK(sink.calls==calls && !telemetry.sessionDue(100000));
    telemetry.beginSession(20);CHECK(!telemetry.sessionDue(1019) && telemetry.sessionDue(1020));
    CHECK(telemetry.counts().keypadChanges==1 && telemetry.counts().touchSamples==1 && telemetry.counts().touchQueued==1 && telemetry.counts().touchReadFaults==1);
    InputTelemetry wrapped;CHECK(wrapped.statusDue(0xfffffff0u) && !wrapped.statusDue(9983) && wrapped.statusDue(9984));
    constexpr unsigned count=30000;std::atomic<unsigned> done{0};
    const std::uint8_t one[]{'P',0,0,0,0x78,0x56,0x34,0x12};
    std::thread producer([&]{for(unsigned i=0;i<count;++i)telemetry.controlQueued('P');++done;});
    std::thread sender([&]{for(unsigned i=0;i<count;++i)telemetry.controlSubmitted(context,one,sizeof one,true);++done;});
    while(done.load()!=2){const auto tx=telemetry.txCounts();CHECK(tx.queued<=count+2 && tx.submitted<=count+2);std::this_thread::yield();}
    producer.join();sender.join();CHECK(telemetry.txCounts().queued==count+2 && telemetry.txCounts().submitted==count+2);
    static_assert(sizeof(InputTelemetry)<=64,"Source diagnostic state stays bounded");
    std::puts("PASS source input/status telemetry: boot counts, exact cadence/wrap, whitelisted rows/refusal and validated concurrent TX totals");
}
