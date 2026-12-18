#pragma once
#include <cstdint>

namespace csos {
enum class BleControllerState : std::uint8_t { Off, Enabled, Retained, Quarantined };

// One firmware-lifetime owner; calls must be serialized. SDK operations are
// synchronous and may block: not for App/RX servicing or an HCI callback.
// A future HCI owner must stop radio activity and quiesce its callbacks before
// close. This module owns only the controller, not host packets or callbacks.
class BleController {
public:
    BleController(const BleController&) = delete;
    BleController& operator=(const BleController&) = delete;
    bool begin();
    // Failed begin may retain resources. False preserves ownership for cleanup;
    // Quarantined has no proven public-SDK recovery during this boot.
    bool close();
    BleControllerState state() const { return state_; }
    // Retained after cleanup; reset when a new begin is admitted.
    std::int32_t lastError() const { return error_; }
private:
    friend BleController& bleController();
    constexpr BleController() = default;
    bool fail(std::int32_t, BleControllerState);
    BleControllerState state_ = BleControllerState::Off;
    std::int32_t error_ = 0;
};
BleController& bleController();
} // namespace csos
