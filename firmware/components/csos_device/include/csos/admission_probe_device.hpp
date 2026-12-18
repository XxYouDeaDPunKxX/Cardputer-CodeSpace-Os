#pragma once
#include "sdkconfig.h"
#include <cstdint>
namespace csos {
#if CONFIG_CSOS_ADMISSION_PROBE
bool initializeAdmissionProbe();
void admissionProbeTransport(void*,std::uint32_t generation);
// Existing BLE worker only, outside its critical section.
void admissionProbePhase(std::uint32_t run,std::uint8_t phase);
// App task only; sibling of H1 so their formatting buffers never nest.
void sampleAdmissionProbe(std::uint32_t now,std::uint32_t context,std::uint32_t attempt,std::uint8_t media);
#else
inline bool initializeAdmissionProbe(){return true;}
inline void admissionProbeTransport(void*,std::uint32_t){}
inline void admissionProbePhase(std::uint32_t,std::uint8_t){}
inline void sampleAdmissionProbe(std::uint32_t,std::uint32_t,std::uint32_t,std::uint8_t){}
#endif
}
