#pragma once
#include "csos/device_resource_snapshot.hpp"
#include "csos/remote_input.hpp"
#include <atomic>
namespace csos {
struct InputTelemetryOutput {
    void* context=nullptr;
    bool (*write)(void*,const char*,std::size_t)=nullptr;
};
struct InputHardwareFacts {int sda=-1,scl=-1,keypadFault=-1;};
struct InputTelemetryCounts {std::uint32_t keypadChanges=0,touchSamples=0,touchQueued=0,touchReadFaults=0;};
struct InputTxCounts {std::uint32_t queued=0,submitted=0;};
// App owns event counts, cadence and output. TX totals are independent relaxed
// observations from existing outbox/worker owners, not a coherent snapshot.
// All counts last for this boot; session entry resets only its output cadence.
class InputTelemetry {
public:
    void beginSession(std::uint32_t now){active_=true;sessionAt_=now;}
    void endSession(){active_=false;}
    bool sessionDue(std::uint32_t);
    bool statusDue(std::uint32_t);
    void keyboardChange(std::uint32_t now,unsigned pressed,RemoteMode,InputTelemetryOutput);
    void touchSample(){if(active_)++counts_.touchSamples;}
    void touchReadFault(){if(active_)++counts_.touchReadFaults;}
    void touchQueued(std::uint32_t now,std::uint32_t frame,std::uint16_t x,std::uint16_t y,std::uint8_t button,InputTelemetryOutput);
    // Called only after the existing outbox validated and copied this record.
    void controlQueued(std::uint8_t kind){if(kind!='m')queued_.fetch_add(1,std::memory_order_relaxed);}
    void controlSubmitted(DesktopRecordContext,const std::uint8_t*,std::size_t,bool written);
    InputTxCounts txCounts() const{return {queued_.load(std::memory_order_relaxed),submitted_.load(std::memory_order_relaxed)};}
    InputTelemetryCounts counts() const{return counts_;}
    void emitSession(std::uint32_t now,std::uint16_t fps,const DeviceResourceSnapshot&,RemoteMode,InputHardwareFacts,InputTelemetryOutput) const;
    void emitStatus(std::uint32_t now,const DeviceResourceSnapshot&,int battery,int rssi,RemoteMode,InputTelemetryOutput) const;
private:
    InputTelemetryCounts counts_;
    std::atomic<std::uint32_t> queued_{0},submitted_{0};
    std::uint32_t sessionAt_=0,statusAt_=0;
    bool active_=false;
};
} // namespace csos
