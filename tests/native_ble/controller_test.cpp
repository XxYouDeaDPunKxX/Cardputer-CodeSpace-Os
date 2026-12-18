#include "csos/ble_controller.hpp"
#include "esp_bt.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(x) do { if(!(x)) {std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#x);std::exit(1);} } while(0)
using namespace csos;
namespace {
esp_bt_controller_status_t status=ESP_BT_CONTROLLER_STATUS_IDLE;
int initError=ESP_OK,enableError=ESP_OK,disableError=ESP_OK,deinitError=ESP_OK;
bool badInit=false,badEnable=false,badDeinit=false;
std::vector<std::string> calls;
}
esp_bt_controller_status_t esp_bt_controller_get_status() { return status; }
esp_err_t esp_bt_controller_init(esp_bt_controller_config_t* config) {
    CHECK(status==ESP_BT_CONTROLLER_STATUS_IDLE && config && config->defaults==54321);
    calls.push_back("init");
    if(initError!=ESP_OK)return initError;
    if(!badInit)status=ESP_BT_CONTROLLER_STATUS_INITED;
    return ESP_OK;
}
esp_err_t esp_bt_controller_enable(esp_bt_mode_t mode) {
    CHECK(status==ESP_BT_CONTROLLER_STATUS_INITED && mode==ESP_BT_MODE_BLE);
    calls.push_back("enable");
    if(enableError!=ESP_OK)return enableError;
    if(!badEnable)status=ESP_BT_CONTROLLER_STATUS_ENABLED;
    return ESP_OK;
}
esp_err_t esp_bt_controller_disable() {
    CHECK(status==ESP_BT_CONTROLLER_STATUS_ENABLED);calls.push_back("disable");
    if(disableError!=ESP_OK)return disableError;
    status=ESP_BT_CONTROLLER_STATUS_INITED;return ESP_OK;
}
esp_err_t esp_bt_controller_deinit() {
    CHECK(status==ESP_BT_CONTROLLER_STATUS_INITED);calls.push_back("deinit");
    if(deinitError!=ESP_OK)return deinitError;
    if(!badDeinit)status=ESP_BT_CONTROLLER_STATUS_IDLE;
    return ESP_OK;
}
int main(int argc,char** argv) {
    CHECK(argc==2);auto& owner=bleController();
    CHECK(owner.state()==BleControllerState::Off && calls.empty());
    CHECK(&owner==&bleController() && owner.close() && calls.empty());
    const std::string mode=argv[1];
    if(mode=="cycle") {
        for(unsigned n=0;n<2;++n) {
            CHECK(owner.begin() && owner.state()==BleControllerState::Enabled);
            const auto before=calls;CHECK(!owner.begin() && calls==before);
            CHECK(owner.close() && owner.state()==BleControllerState::Off);
            CHECK(owner.close() && status==ESP_BT_CONTROLLER_STATUS_IDLE);
        }
        CHECK((calls==std::vector<std::string>{"init","enable","disable","deinit","init","enable","disable","deinit"}));
    }else if(mode=="foreign-init" || mode=="foreign-enabled") {
        status=mode=="foreign-init"?ESP_BT_CONTROLLER_STATUS_INITED:ESP_BT_CONTROLLER_STATUS_ENABLED;
        CHECK(!owner.begin() && owner.state()==BleControllerState::Off);
        CHECK(owner.lastError()==ESP_ERR_INVALID_STATE && owner.close() && calls.empty());
    }else if(mode=="init-failure") {
        initError=ESP_ERR_NO_MEM;CHECK(!owner.begin());
        CHECK(owner.state()==BleControllerState::Quarantined && owner.lastError()==ESP_ERR_NO_MEM);
        CHECK(!owner.begin() && !owner.close() && calls==std::vector<std::string>{"init"});
    }else if(mode=="enable-failure") {
        enableError=ESP_FAIL;CHECK(!owner.begin() && owner.state()==BleControllerState::Retained);
        CHECK(owner.lastError()==ESP_FAIL && !owner.begin());
        CHECK(owner.close() && calls==std::vector<std::string>({"init","enable","deinit"}));
        enableError=ESP_OK;CHECK(owner.begin() && owner.lastError()==ESP_OK && owner.close());
    }else if(mode=="disable-failure") {
        CHECK(owner.begin());disableError=ESP_FAIL;CHECK(!owner.close());
        CHECK(owner.state()==BleControllerState::Retained && owner.lastError()==ESP_FAIL);
        CHECK(!owner.begin() && calls==std::vector<std::string>({"init","enable","disable"}));
        disableError=ESP_OK;CHECK(owner.close());
        CHECK(calls==std::vector<std::string>({"init","enable","disable","disable","deinit"}));
    }else if(mode=="deinit-failure") {
        CHECK(owner.begin());deinitError=ESP_FAIL;CHECK(!owner.close());
        CHECK(owner.state()==BleControllerState::Retained && owner.lastError()==ESP_FAIL);
        CHECK(!owner.begin());deinitError=ESP_OK;CHECK(owner.close());
        CHECK(calls==std::vector<std::string>({"init","enable","disable","deinit","deinit"}));
    }else if(mode=="init-postcondition") {
        badInit=true;CHECK(!owner.begin() && owner.state()==BleControllerState::Quarantined);
        CHECK(owner.lastError()==ESP_ERR_INVALID_STATE && !owner.close() && !owner.begin());
        CHECK(calls==std::vector<std::string>{"init"});
    }else if(mode=="enable-postcondition") {
        badEnable=true;CHECK(!owner.begin() && owner.state()==BleControllerState::Retained);
        CHECK(owner.lastError()==ESP_ERR_INVALID_STATE && owner.close());
        CHECK(calls==std::vector<std::string>({"init","enable","deinit"}));
    }else if(mode=="deinit-postcondition") {
        CHECK(owner.begin());badDeinit=true;CHECK(!owner.close());
        CHECK(owner.state()==BleControllerState::Quarantined && owner.lastError()==ESP_ERR_INVALID_STATE);
        const auto before=calls;CHECK(!owner.close() && !owner.begin() && calls==before);
    }else CHECK(false);
    std::printf("PASS native BLE controller lifetime: %s (simulated SDK)\n",argv[1]);
}
