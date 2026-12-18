#pragma once
template<class... Args> void fakeLog(Args&&...) {}
#define ESP_LOGE(...) fakeLog(__VA_ARGS__)
