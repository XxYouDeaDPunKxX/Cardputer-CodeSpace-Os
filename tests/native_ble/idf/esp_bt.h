#pragma once
#include <cstdint>
// Controlled SDK seam; the target build also compiles against pinned esp_bt.h.
using esp_err_t = int;
inline constexpr int ESP_OK=0, ESP_FAIL=-1, ESP_ERR_NO_MEM=0x101, ESP_ERR_INVALID_STATE=0x103;
inline constexpr int ESP_ERR_TIMEOUT=0x107;
enum esp_bt_controller_status_t {
    ESP_BT_CONTROLLER_STATUS_IDLE,
    ESP_BT_CONTROLLER_STATUS_INITED,
    ESP_BT_CONTROLLER_STATUS_ENABLED
};
enum esp_bt_mode_t { ESP_BT_MODE_BLE=1 };
struct esp_bt_controller_config_t { int defaults; };
#define BT_CONTROLLER_INIT_CONFIG_DEFAULT() { 54321 }
esp_err_t esp_bt_controller_init(esp_bt_controller_config_t*);
esp_err_t esp_bt_controller_enable(esp_bt_mode_t);
esp_err_t esp_bt_controller_disable();
esp_err_t esp_bt_controller_deinit();
esp_bt_controller_status_t esp_bt_controller_get_status();
struct esp_vhci_host_callback_t {
    void (*notify_host_send_available)();
    int (*notify_host_recv)(std::uint8_t*,std::uint16_t);
};
bool esp_vhci_host_check_send_available();
void esp_vhci_host_send_packet(std::uint8_t*,std::uint16_t);
esp_err_t esp_vhci_host_register_callback(const esp_vhci_host_callback_t*);
