#include "csos/desktop_session.hpp"
#include "csos/desktop_inbox.hpp"
#include "csos/desktop_audio.hpp"
#include "csos/frame_trace_device.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "csos/input_telemetry_device.hpp"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mbedtls/platform_util.h"
#include "sdkconfig.h"
#include <algorithm>
namespace csos {
namespace {
bool same(SessionToken a,SessionToken b) { return a.context==b.context && a.attempt==b.attempt; }
std::uint32_t milliseconds() { return static_cast<std::uint32_t>(esp_timer_get_time()/1000); }
struct Lock {
    portMUX_TYPE& mutex;
    explicit Lock(portMUX_TYPE& value):mutex(value) { portENTER_CRITICAL(&mutex); }
    ~Lock() { portEXIT_CRITICAL(&mutex); }
};
// Protocol-only records do not consume application image/media queue slots.
class SessionReceive final : public DesktopReceivePort {
public:
    explicit SessionReceive(DesktopRecordContext context):context_(context),port_(nativeDesktopReceivePort()) {}
    DesktopTransferResult reserve(const DesktopImageRecord& image,DesktopImageLease& lease) override {
        return goodbye<255?DesktopTransferResult::Fault:port_.reserve(image,lease);
    }
    DesktopTransferResult publishImage(const DesktopRecordHeader& header,const DesktopImageRecord& image,const DesktopImageLease& lease) override {
        return goodbye<255?DesktopTransferResult::Fault:port_.publishImage(header,image,lease);
    }
    DesktopTransferResult publishSmall(const DesktopRecordHeader& header,const std::uint8_t* bytes,std::size_t size) override {
        if(goodbye<255) return DesktopTransferResult::Fault;
        if(header.kind=='S' || header.kind=='a' || header.kind=='i') {
            const bool accepted=receiveDesktopAudio(context_,header,bytes,size);
            if(accepted && header.kind=='S' && size>2)frameTraceAudio(static_cast<std::uint16_t>(size-2));
            return accepted?DesktopTransferResult::Accepted:DesktopTransferResult::Fault;
        }
        if(header.kind!='H' && header.kind!='X') return port_.publishSmall(header,bytes,size);
        if(!validateDesktopSmallRecord(header,bytes,size,DesktopRecordDirection::FromHost,context_)) return DesktopTransferResult::Fault;
        if(header.kind=='X') goodbye=bytes[0];
        return DesktopTransferResult::Accepted;
    }
    bool discard(const DesktopImageLease& lease) override { return port_.discard(lease); }
    std::uint8_t goodbye=255;
private:
    DesktopRecordContext context_;
    DesktopReceivePort& port_;
};
class Worker {
public:
    bool initialize();
    bool submit(const DesktopSessionJob&);
    void observe(SessionToken token,bool online,std::uint32_t link) {
        Lock lock(mutex_); observed_=token; online_=online; link_=link;
    }
    DesktopSessionSnapshot snapshot() { Lock lock(mutex_); return status_; }
    bool current(SessionToken token) {
        Lock lock(mutex_);
        return status_.initialized && same(status_.token,token) && same(observed_,token) && online_
            && link_==activeLink_ && !closing_ && status_.phase!=DesktopWorkerPhase::Idle
            && status_.phase!=DesktopWorkerPhase::Closing
            && status_.phase!=DesktopWorkerPhase::Released && status_.phase!=DesktopWorkerPhase::Quarantined;
    }
    bool close(SessionToken token,bool finished) {
        Lock lock(mutex_);
        if(!same(token,status_.token) || status_.phase==DesktopWorkerPhase::Idle
            || status_.phase==DesktopWorkerPhase::Released || status_.phase==DesktopWorkerPhase::Quarantined) return false;
        if(finished) { if(status_.phase!=DesktopWorkerPhase::Closing) return false; appReleased_=true; }
        else { closing_=true; status_.phase=DesktopWorkerPhase::Closing; }
        return true;
    }
    bool acknowledge(SessionToken token) {
        Lock lock(mutex_);
        if(status_.phase!=DesktopWorkerPhase::Released || !same(token,status_.token)) return false;
        previous_=token; status_={}; status_.initialized=true; return true;
    }
private:
    static void entry(void* self) { static_cast<Worker*>(self)->run(); }
    static bool progress(const void* job);
    void run();
    bool session(const DesktopSessionJob&);
    bool pump(const DesktopSessionJob&,DesktopRecordContext,DesktopOutboxToken);
    void receiveSample(std::uint64_t bytes,std::uint32_t at) {
        Lock lock(mutex_);status_.receivedBytes=bytes;status_.receiveSampleAt=at;status_.receiveSampled=true;
    }
    void stage(DesktopWorkerPhase phase) {
        Lock lock(mutex_); status_.phase=closing_?DesktopWorkerPhase::Closing:phase;
    }
    void fail(DesktopSessionFault fault) {
        Lock lock(mutex_);
        if(status_.fault==DesktopSessionFault::None)status_.fault=fault;
        if(status_.firstFault==DesktopSessionFault::None)status_.firstFault=fault;
    }
    void transportFault(DesktopTransportSnapshot value) {
        Lock lock(mutex_); status_.transport=value;
        if(status_.transportCause.fault==DesktopTransportFault::None && value.fault!=DesktopTransportFault::None)status_.transportCause=value;
        if(status_.fault==DesktopSessionFault::None && !(closing_ && value.fault==DesktopTransportFault::Cancelled))
            status_.fault=DesktopSessionFault::Transport;
        if(status_.firstFault==DesktopSessionFault::None)status_.firstFault=status_.fault;
    }
    bool closing() { Lock lock(mutex_); return closing_; }
    portMUX_TYPE mutex_=portMUX_INITIALIZER_UNLOCKED;
    DesktopSessionSnapshot status_{};
    SessionToken observed_{},previous_{};
    std::uint32_t link_=0,activeLink_=0;
    bool online_=false,closing_=false,appReleased_=false;
    QueueHandle_t jobs_=nullptr;
} worker;
bool Worker::progress(const void* job) { return worker.current(static_cast<const DesktopSessionJob*>(job)->token); }
bool Worker::initialize() {
    { Lock lock(mutex_); if(status_.initialized) return status_.phase!=DesktopWorkerPhase::Quarantined; }
    jobs_=xQueueCreate(1,sizeof(DesktopSessionJob));
    if(!jobs_) { fail(DesktopSessionFault::NoMemory); return false; }
    if(xTaskCreatePinnedToCore(entry,"csos-desktop",8192,this,5,nullptr,0)!=pdPASS) {
        vQueueDelete(jobs_); jobs_=nullptr; fail(DesktopSessionFault::NoMemory); return false;
    }
    Lock lock(mutex_); status_={}; status_.initialized=true; return true;
}
bool Worker::submit(const DesktopSessionJob& job) {
    std::array<std::uint8_t,8> header{};
    if(!job.token.context || !job.token.attempt || !job.link || !job.access.valid()
        || !job.access.hasServiceCredentials() || !job.access.hasDesktopCredentials()
        || !codespaceMatchesHost(job.access.name,CONFIG_CSOS_WSS_HOST)
        || !makeDesktopRecordHeader('H',0,DesktopRecordDirection::FromHost,{1,job.capabilities},header)) return false;
    {
        Lock lock(mutex_);
        if(!status_.initialized || status_.phase!=DesktopWorkerPhase::Idle || same(previous_,job.token)
            || !online_ || !same(observed_,job.token) || link_!=job.link) return false;
        status_={}; status_.initialized=true; status_.phase=DesktopWorkerPhase::Connecting; status_.token=job.token;
        closing_=appReleased_=false; activeLink_=job.link;
    }
    if(xQueueSend(jobs_,&job,0)==pdTRUE) return true;
    Lock lock(mutex_); status_={}; status_.initialized=true; return false;
}
bool Worker::pump(const DesktopSessionJob& job,DesktopRecordContext context,DesktopOutboxToken outbox) {
    auto& stream=nativeDesktopTransport(); SessionReceive sink(context); DesktopReceiver receiver(context,sink);
    std::array<std::uint8_t,1024> input{};
    std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> output{};
    std::size_t filled=0,position=0; auto lastRx=milliseconds(),lastPing=lastRx;
    std::uint64_t sentImageGrant=0;
    std::uint64_t receivedBytes=0;auto sampledAt=lastRx;receiveSample(0,sampledAt);
    while(current(job.token)) {
        if(stream.snapshot().state!=DesktopTransportState::Connected) { transportFault(stream.snapshot()); break; }
        if(position==filled) {
            const auto started=rxEpisodeNow();
            filled=stream.read(input.data(),input.size()); position=0;
            rxEpisodeAccount({0,0,rxEpisodeNow()-started,0,0,0,static_cast<std::uint32_t>(filled)});
            if(filled) {lastRx=milliseconds();receivedBytes+=filled;}
        }
        const auto now=milliseconds();
        if(now-sampledAt>=1000u){receiveSample(receivedBytes,now);sampledAt=now;}
        const auto received=receiver.push(input.data()+position,filled-position,now); position+=received.consumed;
        if(sink.goodbye<255) {
            { Lock lock(mutex_); status_.goodbye=sink.goodbye; }
            fail(DesktopSessionFault::Peer); break;
        }
        if(received.status==DesktopReceiveStatus::Failed) {
            { Lock lock(mutex_); status_.receive=received.fault; }
            fail(DesktopSessionFault::Receive); break;
        }
        if(now-lastRx>=8000u) { fail(DesktopSessionFault::ReceiveTimeout); break; }
        if(now-lastPing>=2000u) {
            if(queueDesktopCommand(outbox,'P',nullptr,0,now)!=DesktopOutboxResult::Queued) { fail(DesktopSessionFault::Transmit); break; }
            lastPing=now;
        }
        std::size_t size=0;
        if(!takeDesktopBatch(outbox,output.data(),output.size(),size)) { fail(DesktopSessionFault::Transmit); break; }
        std::uint64_t imageGrant=sentImageGrant;
        if(context.capabilities&DesktopImageAdmission) {
            if(!prepareDesktopImageGrant(context,imageGrant)) { fail(DesktopSessionFault::Transmit);break; }
            if(imageGrant>sentImageGrant) {
                std::array<std::uint8_t,8> header{};
                if(size+16>output.size() || !makeDesktopRecordHeader('c',8,DesktopRecordDirection::ToHost,context,header)) {
                    fail(DesktopSessionFault::Transmit);break;
                }
                std::copy(header.begin(),header.end(),output.begin()+size);size+=8;
                for(unsigned i=0;i<8;++i)output[size++]=static_cast<std::uint8_t>(imageGrant>>(i*8));
            }
        }
        if(size) {
            const auto started=frameTraceNow();
            const bool accepted=stream.write(output.data(),size,8000);
            inputTelemetryControlSubmitted(context,output.data(),size,accepted);
            frameTraceBatch(context,output.data(),size,started,accepted);
            if(!accepted){fail(DesktopSessionFault::Transmit);transportFault(stream.snapshot());break;}
            sentImageGrant=imageGrant;
        }
        if(!filled || received.status==DesktopReceiveStatus::Backpressure) {
            const auto started=rxEpisodeNow();vTaskDelay(1);
            rxEpisodeAccount({0,0,0,rxEpisodeNow()-started});
        }
    }
    receiveSample(receivedBytes,milliseconds());
    if(!closing() && !current(job.token)) fail(DesktopSessionFault::Cancelled);
    const auto cancelled=receiver.cancel();
    if(cancelled.fault==DesktopReceiveFault::Cleanup) { Lock lock(mutex_); status_.receive=cancelled.fault; }
    return cancelled.fault!=DesktopReceiveFault::Cleanup;
}
bool Worker::session(const DesktopSessionJob& job) {
    frameTraceWorkerReset();
    rxEpisodeReset();
    mediaTelemetryReset();
    auto& stream=nativeDesktopTransport(); const auto previous=stream.snapshot();
    const bool began=stream.begin(CONFIG_CSOS_WSS_HOST,job.access.serviceUser,job.access.servicePassword,progress,&job,job.access.githubToken);
    const auto opened=stream.snapshot(); const bool owns=opened.generation!=previous.generation;
    bool inbox=false,outbox=false,clean=true; DesktopOutboxToken outbound{};
    DesktopRecordContext context{};
    if(!owns) fail(opened.state==DesktopTransportState::Quarantined?DesktopSessionFault::Cleanup:DesktopSessionFault::Busy);
    else if(!began) transportFault(opened);
    else {
        stage(DesktopWorkerPhase::Authenticating);
        const auto authenticated=nativeDesktopHandshake(stream,{DesktopRole::Desktop,job.capabilities,job.token.attempt,
            job.access.desktopPin,progress,&job});
        if(!authenticated.ok) {
            { Lock lock(mutex_); status_.handshake=authenticated.fault; }
            if(authenticated.fault==DesktopHandshakeFault::Transport) transportFault(authenticated.transport);
            else if(!(closing() && authenticated.fault==DesktopHandshakeFault::Cancelled)) fail(DesktopSessionFault::Authentication);
        } else if(current(job.token) && (job.capabilities&DesktopImageAdmission)
            && !(authenticated.acceptance.capabilities&DesktopImageAdmission)) {
            fail(DesktopSessionFault::Authentication);
        } else if(current(job.token)) {
            context={authenticated.session,authenticated.acceptance.capabilities};
            inbox=openDesktopInbox(context);
            outbox=inbox && openDesktopOutbox(context,outbound);
            if(!outbox) fail(DesktopSessionFault::NoMemory);
            else {
                { Lock lock(mutex_); status_.session=context.session; status_.acceptance=authenticated.acceptance; status_.outbox=outbound; }
                stage(DesktopWorkerPhase::Streaming); clean=pump(job,context,outbound);
            }
        } else if(!closing()) fail(DesktopSessionFault::Cancelled);
    }
    { Lock lock(mutex_); status_.phase=DesktopWorkerPhase::Closing; }
    if(outbox)clean=requestDesktopAudioStop(outbound) && clean;
    for(;;) { { Lock lock(mutex_); if(appReleased_) break; } vTaskDelay(1); }
    if(outbox) {
        DesktopAudioClose media;
        while((media=closeDesktopAudio(outbound))==DesktopAudioClose::Busy)vTaskDelay(1);
        const bool mediaReleased=media==DesktopAudioClose::Released;
        clean=mediaReleased && clean;
        clean=sealDesktopOutbox(outbound) && clean;
        clean=clearDesktopMicrophone(outbound) && clean;
        std::array<std::uint8_t,DesktopUplink::MaxBatchBytes> output{}; std::size_t size=0;
        if(takeDesktopBatch(outbound,output.data(),output.size(),size)) {
            if(size && stream.snapshot().state==DesktopTransportState::Connected) {
                const auto started=frameTraceNow();
                const bool accepted=stream.write(output.data(),size,8000);
                inputTelemetryControlSubmitted(context,output.data(),size,accepted);
                frameTraceBatch(context,output.data(),size,started,accepted);
                if(!accepted){fail(DesktopSessionFault::Transmit);transportFault(stream.snapshot());}
            }
        } else fail(DesktopSessionFault::Transmit);
        // A retained audio owner still names this outbox. Quarantine both;
        // never free its queue merely because application images are released.
        if(mediaReleased)clean=closeDesktopOutbox(outbound) && clean;
    }
    if(inbox) {
        DesktopInboxResult result;
        // A failed receiver cleanup may retain a Filling lease that no longer
        // has a proven releaser. Quarantine it instead of waiting for reuse.
        while((result=closeDesktopInbox())==DesktopInboxResult::Busy && clean) vTaskDelay(1);
        clean=(result==DesktopInboxResult::Ok) && clean;
    }
    if(owns) {
        clean=stream.close() && clean;
        const auto ended=stream.snapshot(); Lock lock(mutex_); status_.transport=ended;
    }
    return clean && opened.state!=DesktopTransportState::Quarantined;
}
void Worker::run() {
    DesktopSessionJob job;
    for(;;) {
        if(xQueueReceive(jobs_,&job,portMAX_DELAY)!=pdTRUE) continue;
        const bool released=session(job);
        mbedtls_platform_zeroize(&job,sizeof job);
        Lock lock(mutex_);
        status_.phase=released?DesktopWorkerPhase::Released:DesktopWorkerPhase::Quarantined;
        if(!released) {
            if(status_.firstFault==DesktopSessionFault::None)status_.firstFault=DesktopSessionFault::Cleanup;
            status_.fault=DesktopSessionFault::Cleanup;
        }
    }
}
}
bool initializeDesktopSessionWorker() { return worker.initialize(); }
void observeDesktopSession(SessionToken token,bool online,std::uint32_t link) { worker.observe(token,online,link); }
bool submitDesktopSession(const DesktopSessionJob& job) { return worker.submit(job); }
DesktopSessionSnapshot desktopSessionSnapshot() { return worker.snapshot(); }
bool desktopSessionCurrent(SessionToken token) { return worker.current(token); }
bool requestDesktopClose(SessionToken token) { return worker.close(token,false); }
bool finishDesktopClose(SessionToken token) { return worker.close(token,true); }
bool acknowledgeDesktopRelease(SessionToken token) { return worker.acknowledge(token); }
} // namespace csos
