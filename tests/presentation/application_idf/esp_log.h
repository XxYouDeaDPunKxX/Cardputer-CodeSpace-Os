template<class... Args> void applicationReplayLog(const char*,const char*,Args...) {}
#define ESP_LOGI(...) applicationReplayLog(__VA_ARGS__)
#define ESP_LOGE(...) applicationReplayLog(__VA_ARGS__)
#define ESP_LOGW(...) applicationReplayLog(__VA_ARGS__)
