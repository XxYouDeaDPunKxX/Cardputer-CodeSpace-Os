#include "csos/ble_controller.hpp"
#include "esp_bt.h"
#include "sdkconfig.h"

#if !CONFIG_BT_ENABLED || !CONFIG_BT_CONTROLLER_ONLY || !CONFIG_BT_CTRL_HCI_MODE_VHCI
#error "Linux-managed BLE requires controller-only VHCI configuration"
#endif

namespace csos {
BleController& bleController() {
    static BleController owner;
    return owner;
}
bool BleController::fail(std::int32_t error, BleControllerState state) {
    error_=error;
    state_=state;
    return false;
}
bool BleController::begin() {
    if(state_!=BleControllerState::Off)return false;
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE) {
        error_=ESP_ERR_INVALID_STATE;
        return false; // Never acquire or close another owner's controller.
    }
    error_=ESP_OK;
    esp_bt_controller_config_t config=BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    const auto initialized=esp_bt_controller_init(&config);
    // Pinned SDK has early failures after acquiring power/PHY resources. IDLE
    // alone does not prove rollback; public deinit cannot release that state.
    if(initialized!=ESP_OK)return fail(initialized,BleControllerState::Quarantined);
    state_=BleControllerState::Retained;
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_INITED)
        return fail(ESP_ERR_INVALID_STATE,BleControllerState::Quarantined);
    const auto enabled=esp_bt_controller_enable(ESP_BT_MODE_BLE);
    if(enabled!=ESP_OK)return fail(enabled,BleControllerState::Retained);
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_ENABLED)
        return fail(ESP_ERR_INVALID_STATE,BleControllerState::Retained);
    state_=BleControllerState::Enabled;
    return true;
}
bool BleController::close() {
    if(state_==BleControllerState::Off)return true;
    if(state_==BleControllerState::Quarantined)return false;
    state_=BleControllerState::Retained;
    if(esp_bt_controller_get_status()==ESP_BT_CONTROLLER_STATUS_ENABLED) {
        const auto disabled=esp_bt_controller_disable();
        if(disabled!=ESP_OK)return fail(disabled,BleControllerState::Retained);
    }
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_INITED)
        return fail(ESP_ERR_INVALID_STATE,BleControllerState::Quarantined);
    const auto released=esp_bt_controller_deinit();
    if(released!=ESP_OK)return fail(released,BleControllerState::Retained);
    if(esp_bt_controller_get_status()!=ESP_BT_CONTROLLER_STATUS_IDLE)
        return fail(ESP_ERR_INVALID_STATE,BleControllerState::Quarantined);
    state_=BleControllerState::Off;
    return true;
}
} // namespace csos
