#pragma once
#include "csos/control_worker.hpp"
namespace csos {
// Serial control worker callback. Success requires the actual paired proof,
// acceptance and transport cleanup. Never input, presence or first-frame state.
void nativeDesktopProbe(const ControlJob&,ControlResult&);
} // namespace csos
