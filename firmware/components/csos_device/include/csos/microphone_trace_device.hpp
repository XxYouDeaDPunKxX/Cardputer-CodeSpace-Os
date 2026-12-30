#pragma once
#include "sdkconfig.h"
#include "csos/microphone_trace.hpp"
#if CONFIG_CSOS_MICROPHONE_TRACE
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <atomic>
#endif
namespace csos {
#if CONFIG_CSOS_MICROPHONE_TRACE
// Audio worker alone owns begin/record/close. Caller must retain this object
// while close returns false; no queue is freed before the consumer's last use.
class MicrophoneTraceCapture {
public:
    bool begin(bool captureActive);
    bool record(MicrophoneTraceFields,const std::array<std::int16_t,256>& input,
                const std::array<std::int16_t,256>& output);
    bool close();
    bool busy() const {return queue_!=nullptr;}
    bool recording() const {return running_.load(std::memory_order_acquire);}
    std::uint32_t drops() const {return drops_.load(std::memory_order_relaxed);}
private:
    static void entry(void*);
    QueueHandle_t queue_=nullptr;
    std::atomic<bool> running_{false},finished_{true};
    std::atomic<std::uint32_t> drops_{0};
};
#endif
} // namespace csos
