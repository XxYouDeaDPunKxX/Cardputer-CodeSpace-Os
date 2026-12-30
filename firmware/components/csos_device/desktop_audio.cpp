#include "csos/desktop_audio.hpp"
#include "csos/audio_device.hpp"
#include "csos/audio_capture.hpp"
#include "csos/audio_playback.hpp"
#include "csos/microphone_trace_device.hpp"
#include "csos/rx_audio_episode_device.hpp"
#include "csos/media_telemetry_device.hpp"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <new>
namespace csos {
namespace {
std::uint32_t now() {return static_cast<std::uint32_t>(esp_timer_get_time()/1000);}
bool same(DesktopOutboxToken a,DesktopOutboxToken b) {return a.session==b.session && a.generation==b.generation;}
struct Guard {
    SemaphoreHandle_t mutex;
    explicit Guard(SemaphoreHandle_t value):mutex(value) {xSemaphoreTake(mutex,portMAX_DELAY);}
    ~Guard() {xSemaphoreGive(mutex);}
};
struct AudioOwner final:AudioCapturePort {
    AudioOwner(DesktopRecordContext ctx,DesktopOutboxToken out,SemaphoreHandle_t lock,
        std::uint8_t volume,std::uint8_t micDb,std::uint8_t outputDb)
        :context(ctx),outbox(out),mutex(lock),capture(*this,codec) {
        status.volume=volume;status.micDb=micDb;status.outputDb=outputDb;
        status.playbackWanted=true;status.running=true;
    }
    DesktopRecordContext context;
    DesktopOutboxToken outbox;
    SemaphoreHandle_t mutex;
    AudioCodec codec;
    AudioPlayback playback;
    AudioCapture capture;
    DesktopAudioSnapshot status{};
    std::atomic<bool> finished{false};
    bool stopping=false,clean=false,askProfile=true,playbackPending=false,capturePending=false;
    std::uint16_t pendingEpoch=0;
    bool pendingCapture=false;
    std::uint32_t request=0,activeRequest=0;
#if CONFIG_CSOS_MICROPHONE_TRACE
    MicrophoneTraceCapture trace;
    std::uint32_t traceId=0,traceSequence=0,traceRxSamples=0,traceTxSamples=0;
#endif
    void clearTraceRequestLocked() {
#if CONFIG_CSOS_MICROPHONE_TRACE
        status.traceWanted=false;
#endif
    }
    bool enqueue(const std::uint8_t* bytes,std::size_t size,std::uint32_t at) override {
        Guard lock(mutex);
        if(stopping || !status.captureWanted || !status.captureActive || request!=activeRequest)return false;
        return queueDesktopCommand(outbox,'m',bytes,size,at)==DesktopOutboxResult::Queued;
    }
    bool clear() override {Guard lock(mutex);return clearDesktopMicrophone(outbox);}
    void stopLocked() {
        stopping=true;status.captureWanted=status.hostReady=false;status.remoteState=0;
        clearTraceRequestLocked();
        if(!clearDesktopMicrophone(outbox)) {status.fault=DesktopAudioFault::Outbox;status.error=7;}
    }
    bool control(std::uint8_t kind,const std::uint8_t* bytes,std::size_t size) {
        const auto result=queueDesktopCommand(outbox,kind,bytes,size,now());
        if(result==DesktopOutboxResult::Queued)return true;
        if(result!=DesktopOutboxResult::Busy) {status.fault=DesktopAudioFault::Outbox;status.error=7;stopLocked();}
        return false;
    }
    void flushLocked() {
        const std::uint8_t version=AudioProfile::Version;
        if(askProfile)askProfile=!control('a',&version,1);
        if(playbackPending) {
            const std::uint8_t enabled=status.negotiated && status.playbackWanted;
            playbackPending=!control('U',&enabled,1);
        }
        if(capturePending) {
            const std::uint8_t bytes[]{std::uint8_t(status.token),std::uint8_t(status.token>>8),
                std::uint8_t(pendingEpoch),std::uint8_t(pendingEpoch>>8),std::uint8_t(pendingCapture)};
            capturePending=!control('u',bytes,sizeof bytes);
        }
    }
    void captureControlLocked(std::uint16_t epoch,bool on) {pendingEpoch=epoch;pendingCapture=on;capturePending=true;}
    void deviceFault() {Guard lock(mutex);status.fault=DesktopAudioFault::Device;status.error=8;stopLocked();}
    bool stopCapture() {
        const bool disabled=audioDevice().capture(false);
        const bool cleared=capture.end();
        Guard lock(mutex);status.captureActive=status.hostReady=false;
        clearTraceRequestLocked();
        captureControlLocked(status.epoch,false);
        if(!disabled || !cleared) {status.error=disabled?7:8;status.fault=disabled?DesktopAudioFault::Outbox:DesktopAudioFault::Device;stopLocked();return false;}
        return true;
    }
    void run() {
        const bool initialized=audioDevice().initialize();
        {Guard lock(mutex);status.healthy=initialized;if(!initialized){status.error=8;status.fault=DesktopAudioFault::Device;stopLocked();}}
        AudioBlock out{},in{};
        int previousMic=-1,previousOut=-1;
        std::int32_t micGain=65536,outGain=65536;
        for(;;) {
            mediaAudioCycle();
            bool want,active;std::uint32_t desiredRequest;std::uint16_t token;
            unsigned currentMic,currentOut,currentVolume;
            {
                Guard lock(mutex);if(stopping)break;
                flushLocked();if(stopping)break;
                want=status.captureWanted && status.negotiated;active=status.captureActive;
                desiredRequest=request;token=status.token;
                currentMic=status.micDb;currentOut=status.outputDb;currentVolume=status.volume;
            }
            if(active && (!want || desiredRequest!=activeRequest)) {if(!stopCapture())break;active=false;}
            if(want && !active) {
                std::uint16_t epoch;
                {
                    Guard lock(mutex);
                    if(status.epoch==std::numeric_limits<std::uint16_t>::max()) {
                        status.fault=DesktopAudioFault::Epoch;status.captureWanted=false;continue;
                    }
                    epoch=++status.epoch;
                }
                if(!capture.begin(token,epoch) || !audioDevice().capture(true)) {deviceFault();break;}
#if CONFIG_CSOS_MICROPHONE_TRACE
                traceRxSamples=0;
#endif
                {
                    Guard lock(mutex);
                    status.captureActive=true;activeRequest=desiredRequest;status.overflows=0;
                    if(!stopping && status.captureWanted && request==desiredRequest) {
                        captureControlLocked(epoch,true);flushLocked();
                    }
                }
                active=true;
            }
#if CONFIG_CSOS_MICROPHONE_TRACE
            bool wantTrace;
            {Guard lock(mutex);wantTrace=status.traceWanted && status.captureWanted && status.captureActive && !stopping;}
            if(!wantTrace || !trace.recording())trace.close();
            if(wantTrace && !trace.busy()) {
                const bool started=trace.begin(true);
                if(started){++traceId;traceSequence=0;}
                Guard lock(mutex);
                if(!started){status.traceWanted=false;status.error=5;}
                else if(status.error==5)status.error=0;
            }
            {Guard lock(mutex);status.traceActive=trace.recording();
                status.traceStopping=trace.busy() && !status.traceActive;status.traceDrops=trace.drops();}
#endif
            if(int(currentMic)!=previousMic){micGain=audioGainQ16(currentMic);previousMic=int(currentMic);}
            if(int(currentOut)!=previousOut){outGain=audioGainQ16(currentOut);previousOut=int(currentOut);}
            {
                Guard lock(mutex);
                mediaAudioBuffer(playback.queued());
                const auto before=playback.queued();
                const bool played=playback.render(codec,currentVolume,outGain,out);
                mediaPlaybackRender(before,playback.queued(),played);
                status.playbackDrops=playback.drops();status.underruns=playback.underruns();
            }
            const auto writeAt=mediaNow();
#if CONFIG_CSOS_MICROPHONE_TRACE
            const auto blockTx=traceTxSamples;traceTxSamples+=AudioProfile::DeviceSamples;
#endif
            const bool written=audioDevice().write(out);
            mediaAudioWrite(mediaNow()-writeAt);
            if(!written){deviceFault();break;}
            mediaPlaybackWritten();
            if(active) {
                if(!audioDevice().read(in)){deviceFault();break;}
                const auto processAt=mediaNow();
#if CONFIG_CSOS_MICROPHONE_TRACE
                {
                    Guard lock(mutex);
                    if(trace.recording() && status.traceWanted && status.captureWanted && status.captureActive
                        && request==activeRequest && !stopping) {
                        const MicrophoneTraceFields fields{traceSequence++,(traceId<<16)|status.epoch,
                            traceRxSamples,blockTx,now(),std::uint8_t(currentMic),std::uint8_t(currentOut),std::uint8_t(currentVolume)};
                        trace.record(fields,in,out); // Copy/timeout0 queue only; CRC/USB belong to its consumer.
                        status.traceDrops=trace.drops();
                    }
                }
                traceRxSamples+=AudioProfile::DeviceSamples;
#endif
                capture.block(in,micGain,now()); // enqueue itself gates late/stopped generations.
                mediaMicrophoneProcess(mediaNow()-processAt);
                const auto overflows=audioDevice().overflows();
                Guard lock(mutex);
                status.captureDrops=capture.drops();status.capturePackets=capture.packets();status.overflows=overflows;
                if(overflows) {status.error=3;status.captureWanted=status.hostReady=false;clearTraceRequestLocked();clearDesktopMicrophone(outbox);}
            }
            rxEpisodeService();
#if CONFIG_CSOS_MEDIA_TELEMETRY
            if(mediaTelemetryDue()) {
                DesktopAudioSnapshot sample;std::uint32_t limited,micLimited;
                {Guard lock(mutex);sample=status;limited=playback.limited();micLimited=capture.limited();}
                mediaTelemetryService(sample,limited,micLimited);
            }
#endif
            vTaskDelay(1);
        }
        // The socket closes after these producers stop. If uoff is queue-busy
        // during session teardown, matching transport EOF closes host capture.
        bool wasActive;
        {Guard lock(mutex);wasActive=status.captureActive;stopLocked();}
        if(wasActive)stopCapture();
        const bool cleared=capture.end();
        const bool released=audioDevice().close();
#if CONFIG_CSOS_MICROPHONE_TRACE
        // Keep this audio owner alive while its diagnostic consumer can still
        // access the queue, including after I2S itself has already closed.
        while(!trace.close())vTaskDelay(1);
#endif
        {
            Guard lock(mutex);clean=cleared && released;
            status.healthy=status.captureActive=status.hostReady=status.negotiated=false;
#if CONFIG_CSOS_MICROPHONE_TRACE
            status.traceActive=status.traceStopping=false;status.traceDrops=trace.drops();
#endif
            if(!clean)status.fault=DesktopAudioFault::Cleanup;
        }
    }
    static void entry(void* arg) {
        auto* audio=static_cast<AudioOwner*>(arg);audio->run();
        audio->finished.store(true,std::memory_order_release);
        // No subsequent access to audio: protocol can now release its buffers.
        // ESP-IDF reclaims this task's own stack separately through idle.
        vTaskDelete(nullptr);
    }
};
portMUX_TYPE publication=portMUX_INITIALIZER_UNLOCKED;
AudioOwner* active=nullptr;
DesktopOutboxToken failedStart{};
AudioOwner* current() {portENTER_CRITICAL(&publication);auto* value=active;portEXIT_CRITICAL(&publication);return value;}
void publish(AudioOwner* value) {portENTER_CRITICAL(&publication);active=value;if(value)failedStart={};portEXIT_CRITICAL(&publication);}
bool memoryFailure(DesktopOutboxToken token) {portENTER_CRITICAL(&publication);failedStart=token;portEXIT_CRITICAL(&publication);return false;}
}
bool startDesktopAudio(DesktopRecordContext context,DesktopOutboxToken token,
    std::uint8_t volume,std::uint8_t micDb,std::uint8_t outputDb) {
    if(volume>10 || micDb>20 || outputDb>20)return false;
    if(current() || context.session!=token.session || !token.generation || !(context.capabilities&DesktopDuplex)
        || !clearDesktopMicrophone(token))return false;
    const auto mutex=xSemaphoreCreateMutex();if(!mutex)return memoryFailure(token);
    auto* storage=heap_caps_malloc(sizeof(AudioOwner),MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT);
    if(!storage){vSemaphoreDelete(mutex);return memoryFailure(token);}
    auto* audio=new(storage)AudioOwner(context,token,mutex,volume,micDb,outputDb);
    publish(audio);
    if(xTaskCreatePinnedToCore(AudioOwner::entry,"csos-duplex",8192,audio,4,nullptr,0)==pdPASS)return true;
    {Guard lock(mutex);audio->status.fault=DesktopAudioFault::Task;audio->stopping=true;audio->clean=true;}
    audio->finished.store(true,std::memory_order_release);return false;
}
bool receiveDesktopAudio(DesktopRecordContext context,const DesktopRecordHeader& record,const std::uint8_t* bytes,std::size_t size) {
    if((record.kind!='a' && record.kind!='i' && record.kind!='S')
        || !validateDesktopSmallRecord(record,bytes,size,DesktopRecordDirection::FromHost,context))return false;
    auto* audio=current();if(!audio)return true;
    if(audio->context.session!=context.session || audio->context.capabilities!=context.capabilities)return false;
    Guard lock(audio->mutex);if(audio->stopping)return true;
    auto& state=audio->status;
    if(record.kind=='a') {
        const auto token=std::uint16_t(bytes[3])|std::uint16_t(bytes[4])<<8;
        if(bytes[0]==AudioProfile::Version && (unsigned(bytes[1])|(unsigned(bytes[2])<<8))==AudioProfile::Rate && token) {
            if(state.negotiated && state.token!=token)return true;
            state.token=token;state.negotiated=true;
        }
        audio->playbackPending=true;
    }else if(record.kind=='S') {
        if(state.healthy && state.negotiated && state.playbackWanted){
            rxEpisodeAudio();mediaAudio(size-2);
            const bool accepted=audio->playback.receive(bytes+2,size-2);
            mediaPlaybackReceive(size-2,accepted);
        }
    }else {
        const auto token=std::uint16_t(bytes[0])|std::uint16_t(bytes[1])<<8;
        const auto epoch=std::uint16_t(bytes[2])|std::uint16_t(bytes[3])<<8;
        if(token!=state.token || epoch!=state.epoch || !state.captureActive || !state.captureWanted
            || audio->activeRequest!=audio->request)return true;
        state.remoteState=bytes[4];state.hostReady=bytes[4]==2 && state.captureWanted && state.captureActive;
        if(bytes[4]==3){state.error=6;state.captureWanted=state.hostReady=false;audio->clearTraceRequestLocked();clearDesktopMicrophone(audio->outbox);}
    }
    return true;
}
bool requestDesktopAudio(DesktopOutboxToken token,DesktopAudioCommand command,int value) {
    auto* audio=current();if(!audio || !same(token,audio->outbox))return false;
    Guard lock(audio->mutex);if(audio->stopping)return false;
    auto& state=audio->status;
    switch(command) {
    case DesktopAudioCommand::Playback:
        if(value!=0 && value!=1)return false;
        if(!value)mediaPlaybackDiscard(audio->playback.queued());
        state.playbackWanted=value;audio->playback.enabled(value);audio->playbackPending=true;return true;
    case DesktopAudioCommand::Capture:
        if(value!=0 && value!=1)return false;
        if(!value)audio->clearTraceRequestLocked();
        if(value && (!state.healthy || !state.negotiated)){state.error=1;return false;}
        if(value && state.epoch==std::numeric_limits<std::uint16_t>::max()){state.fault=DesktopAudioFault::Epoch;return false;}
        if(state.captureWanted==bool(value))return true;
        if(!clearDesktopMicrophone(token)){state.error=7;return false;}
        if(audio->request==std::numeric_limits<std::uint32_t>::max()){state.fault=DesktopAudioFault::Epoch;return false;}
        ++audio->request;state.captureWanted=value;state.hostReady=false;state.remoteState=value?1:0;
        if(value)state.error=0;
        return true;
    case DesktopAudioCommand::Volume:state.volume=std::clamp(int(state.volume)+std::clamp(value,-10,10),0,10);return true;
    case DesktopAudioCommand::MicGain:state.micDb=std::clamp(int(state.micDb)+std::clamp(value,-20,20),0,20);return true;
    case DesktopAudioCommand::OutputGain:state.outputDb=std::clamp(int(state.outputDb)+std::clamp(value,-20,20),0,20);return true;
    case DesktopAudioCommand::Trace:
#if CONFIG_CSOS_MICROPHONE_TRACE
        if((value!=0 && value!=1) || (value && (!state.captureActive || !state.captureWanted)))return false;
        state.traceWanted=value;return true;
#else
        return false;
#endif
    }
    return false;
}
DesktopAudioSnapshot desktopAudioSnapshot(DesktopOutboxToken token) {
    auto* audio=current();
    if(!audio) {
        DesktopAudioSnapshot result;
        portENTER_CRITICAL(&publication);
        if(token.generation && same(token,failedStart))result.fault=DesktopAudioFault::Memory;
        portEXIT_CRITICAL(&publication);return result;
    }
    if(!same(token,audio->outbox))return {};
    Guard lock(audio->mutex);auto result=audio->status;
    result.running=!audio->finished.load(std::memory_order_acquire);return result;
}
bool requestDesktopAudioStop(DesktopOutboxToken token) {
    auto* audio=current();if(!audio)return true;
    if(!same(token,audio->outbox))return false;
    Guard lock(audio->mutex);audio->stopLocked();return true;
}
DesktopAudioClose closeDesktopAudio(DesktopOutboxToken token) {
    auto* audio=current();if(!audio)return DesktopAudioClose::Released;
    if(!same(token,audio->outbox))return DesktopAudioClose::Foreign;
    bool clean;
    if(!audio->finished.load(std::memory_order_acquire))return DesktopAudioClose::Busy;
    {Guard lock(audio->mutex);clean=audio->clean;}
    if(!clean && (!audio->capture.end() || !audioDevice().close()))return DesktopAudioClose::Fault;
    const auto mutex=audio->mutex;publish(nullptr);audio->~AudioOwner();heap_caps_free(audio);vSemaphoreDelete(mutex);
    return DesktopAudioClose::Released;
}
} // namespace csos
