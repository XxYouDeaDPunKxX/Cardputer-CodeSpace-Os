#pragma once
#include "sdkconfig.h"
#include "csos/input_telemetry.hpp"
namespace csos {
// App owns lifetime, cadence, UI events and emission. Queue/Submitted are
// counters only in the existing outbox/worker; no SDK/output under their locks.
#if CONFIG_CSOS_INPUT_TELEMETRY
void inputTelemetryBegin(std::uint32_t);
void inputTelemetryEnd();
bool inputTelemetrySessionDue(std::uint32_t);
bool inputTelemetryStatusDue(std::uint32_t);
void inputTelemetryKeyboard(std::uint32_t,unsigned,RemoteMode);
void inputTelemetryTouchSample();
void inputTelemetryTouchReadFault();
void inputTelemetryTouchQueued(std::uint32_t,const std::uint8_t*,std::size_t);
void inputTelemetryControlQueued(std::uint8_t);
void inputTelemetryControlSubmitted(DesktopRecordContext,const std::uint8_t*,std::size_t,bool);
void inputTelemetrySession(std::uint32_t,std::uint16_t,RemoteMode);
void inputTelemetryStatus(std::uint32_t,const DeviceResourceSnapshot&,int battery,int rssi,RemoteMode);
#else
inline void inputTelemetryBegin(std::uint32_t){}
inline void inputTelemetryEnd(){}
inline bool inputTelemetrySessionDue(std::uint32_t){return false;}
inline bool inputTelemetryStatusDue(std::uint32_t){return false;}
inline void inputTelemetryKeyboard(std::uint32_t,unsigned,RemoteMode){}
inline void inputTelemetryTouchSample(){}
inline void inputTelemetryTouchReadFault(){}
inline void inputTelemetryTouchQueued(std::uint32_t,const std::uint8_t*,std::size_t){}
inline void inputTelemetryControlQueued(std::uint8_t){}
inline void inputTelemetryControlSubmitted(DesktopRecordContext,const std::uint8_t*,std::size_t,bool){}
inline void inputTelemetrySession(std::uint32_t,std::uint16_t,RemoteMode){}
inline void inputTelemetryStatus(std::uint32_t,const DeviceResourceSnapshot&,int,int,RemoteMode){}
#endif
} // namespace csos
