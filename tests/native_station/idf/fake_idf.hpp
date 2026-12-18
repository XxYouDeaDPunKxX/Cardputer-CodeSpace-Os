#pragma once
// Deliberate test double for unavailable device I/O. The unchanged production
// adapter is compiled separately against the real SDK by the native build.
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
constexpr int ESP_OK=0, ESP_ERR_INVALID_STATE=1, ESP_ERR_NO_MEM=2;
constexpr int ESP_ERR_WIFI_NOT_STARTED=3, ESP_ERR_WIFI_NOT_CONNECT=4;
constexpr int ESP_ERR_TIMEOUT=7;
constexpr int ESP_FAIL=8;
constexpr int WIFI_AUTH_OPEN=0, WIFI_AUTH_WPA2_PSK=3;
constexpr int WIFI_MODE_STA=1, WIFI_STORAGE_RAM=1, WIFI_PS_NONE=0, WIFI_IF_STA=0;
constexpr int ESP_EVENT_ANY_ID=-1;
constexpr int WIFI_EVENT_STA_START=1, WIFI_EVENT_STA_STOP=2, WIFI_EVENT_STA_DISCONNECTED=3;
constexpr int IP_EVENT_STA_GOT_IP=4, IP_EVENT_STA_LOST_IP=5, IP_EVENT_GOT_IP6=6;
using esp_event_base_t = const char*;
extern const char* WIFI_EVENT;
extern const char* IP_EVENT;
using esp_event_handler_t = void (*)(void*,esp_event_base_t,std::int32_t,void*);
using esp_event_handler_instance_t = void*;
struct portMUX_TYPE {};
#define portMUX_INITIALIZER_UNLOCKED {}
void fakeEnter(); void fakeExit();
#define portENTER_CRITICAL(mux) fakeEnter()
#define portEXIT_CRITICAL(mux) fakeExit()
#define ESP_LOGE(...) ((void)0)
struct esp_netif_t {};
struct esp_netif_config_t {};
#define ESP_NETIF_DEFAULT_WIFI_STA() esp_netif_config_t{}
struct wifi_init_config_t { int nvs_enable=1; };
#define WIFI_INIT_CONFIG_DEFAULT() wifi_init_config_t{}
struct wifi_config_t { struct { std::uint8_t ssid[32]{}, password[64]{}; } sta; };
struct wifi_ap_record_t { std::uint8_t ssid[33]{}; std::int8_t rssi=0; int authmode=WIFI_AUTH_OPEN; std::uint8_t primary=0; };
struct wifi_scan_config_t {};
using BaseType_t=int;
using TaskFunction_t=void (*)(void*);
using TaskHandle_t=void*;
constexpr int pdPASS=1, tskIDLE_PRIORITY=0;
BaseType_t xTaskCreate(TaskFunction_t,const char*,std::uint32_t,void*,unsigned,TaskHandle_t*);
void vTaskDelete(TaskHandle_t);
esp_err_t esp_wifi_scan_start(const wifi_scan_config_t*,bool);
esp_err_t esp_wifi_scan_stop();
esp_err_t esp_wifi_scan_get_ap_num(std::uint16_t*);
esp_err_t esp_wifi_scan_get_ap_records(std::uint16_t*,wifi_ap_record_t*);
esp_err_t esp_wifi_scan_get_ap_record(wifi_ap_record_t*);
esp_err_t esp_wifi_clear_ap_list();
struct esp_netif_ip_info_t { struct { std::uint32_t addr=0; } ip; };
struct ip_event_got_ip_t { esp_netif_t* esp_netif; esp_netif_ip_info_t ip_info; };
struct wifi_event_sta_disconnected_t { std::uint16_t reason; };
esp_err_t esp_netif_init();
esp_err_t esp_event_loop_create_default();
esp_netif_t* esp_netif_new(const esp_netif_config_t*);
esp_err_t esp_netif_attach_wifi_station(esp_netif_t*);
esp_err_t esp_wifi_set_default_wifi_sta_handlers();
esp_err_t esp_wifi_init(const wifi_init_config_t*);
esp_err_t esp_wifi_set_storage(int);
esp_err_t esp_wifi_set_mode(int);
esp_err_t esp_wifi_set_ps(int);
esp_err_t esp_event_handler_instance_register(esp_event_base_t,int,esp_event_handler_t,void*,esp_event_handler_instance_t*);
esp_err_t esp_event_handler_instance_unregister(esp_event_base_t,int,esp_event_handler_instance_t);
esp_err_t esp_wifi_deinit();
esp_err_t esp_wifi_clear_default_wifi_driver_and_handlers(esp_netif_t*);
void esp_netif_destroy(esp_netif_t*);
esp_err_t esp_wifi_stop();
esp_err_t esp_wifi_start();
esp_err_t esp_wifi_connect();
esp_err_t esp_wifi_set_config(int,const wifi_config_t*);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t*);
esp_err_t esp_netif_get_ip_info(esp_netif_t*,esp_netif_ip_info_t*);
bool esp_netif_is_netif_up(esp_netif_t*);
const char* esp_err_to_name(esp_err_t);
