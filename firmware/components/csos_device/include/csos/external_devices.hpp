#pragma once

#include "csos/external_display.hpp"

namespace csos {
// Initialize after board boot. Local application owns SPI2 before Linux; the
// session presentation task owns SPI2/touch after the checked handoff.
// Independent PWM remains application-owned; see ExternalDisplay::setBrightness.
ExternalDisplay& externalDisplay();
}
