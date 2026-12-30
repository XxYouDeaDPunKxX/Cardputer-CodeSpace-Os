#pragma once
#include "csos/control_runtime.hpp"
#include "csos/network_change.hpp"
namespace csos {
using ControlProbe=void (*)(const ControlJob&,ControlResult&);
struct NativeControlDiagnostic {
    bool initialized=false,quarantined=false;
    ControlFault fault=ControlFault::None;
    std::int32_t nativeError=0;
};
// Boot-only after the owned netif/event loop exists. Callback lifetime is the
// firmware lifetime; it runs only on this serial worker, never on the UI task.
bool initializeControlWorker(ControlProbe probe=nullptr);
ControlPort& nativeControlPort();
// Application task updates this after network/Home changes and before dispatch.
// Worker reads only this bounded copy, never mutable Home/station internals.
void observeControlContext(std::uint32_t context,const StationObservation&);
NativeControlDiagnostic nativeControlDiagnostic();
// Bounded current-job observation for the serial probe's cancellation checks;
// reads the worker's copy, never UI state, and performs no network I/O.
bool controlJobCurrent(const ControlJob&);
} // namespace csos
