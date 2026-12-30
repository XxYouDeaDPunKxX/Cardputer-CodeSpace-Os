#include "csos/desktop_handshake.hpp"
#include "csos/desktop_auth.hpp"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include <algorithm>
namespace csos {
namespace {
std::uint32_t milliseconds() { return static_cast<std::uint32_t>(esp_timer_get_time()/1000); }
class Handshake {
public:
    Handshake(DesktopTransport& stream,const DesktopHandshakeRequest& request):stream_(stream),request_(request) {}
    DesktopHandshakeResult run() { result_.ok=valid() && exchange(); return result_; }
private:
    bool fail(DesktopHandshakeFault fault,std::int32_t error=0) {
        result_.fault=fault; result_.nativeError=error; return false;
    }
    bool valid() {
        constexpr auto base=DesktopJpeg|DesktopInput;
        std::array<std::uint8_t,8> header{};
        if(!request_.attempt || !request_.pin || !request_.current
            || (request_.role!=DesktopRole::Probe && request_.role!=DesktopRole::Desktop)
            || (request_.role==DesktopRole::Probe && request_.requestedCapabilities)
            || (request_.role==DesktopRole::Desktop && (request_.requestedCapabilities&base)!=base)
            || !makeDesktopRecordHeader('H',0,DesktopRecordDirection::FromHost,{1,request_.requestedCapabilities|base},header))
            return fail(DesktopHandshakeFault::Configuration);
        std::size_t length=0;
        while(length<65 && request_.pin[length]) {
            const auto c=static_cast<unsigned char>(request_.pin[length++]);
            if(c<32 || c>126) return fail(DesktopHandshakeFault::Configuration);
        }
        return (length && length<=64) || fail(DesktopHandshakeFault::Configuration);
    }
    bool current() {
        if(request_.current(request_.context)) return true;
        stream_.cancel(); return fail(DesktopHandshakeFault::Cancelled);
    }
    bool transportFailure() {
        result_.transport=stream_.snapshot();
        return fail(DesktopHandshakeFault::Transport,result_.transport.nativeError);
    }
    bool exact(std::uint8_t* bytes,std::size_t size,std::uint32_t started,std::uint32_t timeout) {
        std::size_t copied=0;
        while(copied<size) {
            if(!current()) return false;
            if(stream_.snapshot().state!=DesktopTransportState::Connected) return transportFailure();
            if(milliseconds()-started>=timeout) return fail(DesktopHandshakeFault::Timeout,ESP_ERR_TIMEOUT);
            const auto got=stream_.read(bytes+copied,size-copied); copied+=got;
            if(!got) vTaskDelay(1);
        }
        return true;
    }
    bool refused(std::uint32_t started,std::uint32_t timeout) {
        std::uint8_t reason=0;
        if(!exact(&reason,1,started,timeout)) return false;
        return fail(reason==1?DesktopHandshakeFault::PinRejected:reason==5?DesktopHandshakeFault::Unavailable
            :DesktopHandshakeFault::Protocol,reason);
    }
    bool exchange() {
        for(;;) {
            if(!current()) return false;
            const auto state=stream_.snapshot().state;
            if(state==DesktopTransportState::Connected) break;
            if(state!=DesktopTransportState::Connecting) return transportFailure();
            vTaskDelay(1);
        }
        std::array<std::uint8_t,29> bytes{}; const auto helloStarted=milliseconds();
        if(!exact(bytes.data(),1,helloStarted,3000)) return false;
        if(bytes[0]=='X') return refused(helloStarted,3000);
        if(!exact(bytes.data()+1,28,helloStarted,3000)) return false;
        DesktopChallenge challenge;
        if(!parseDesktopChallenge(bytes.data(),bytes.size(),challenge)) return fail(DesktopHandshakeFault::Protocol);
        constexpr auto base=DesktopJpeg|DesktopInput;
        if((challenge.capabilities&base)!=base) return fail(DesktopHandshakeFault::Unavailable);
        DesktopReply reply{}; DesktopReplyPrefix prefix{};
        if(!buildDesktopReply(challenge,request_.role,request_.requestedCapabilities,request_.attempt,request_.pin,reply))
            return fail(DesktopHandshakeFault::NoMemory);
        std::copy_n(reply.begin(),prefix.size(),prefix.begin());
        const bool sent=current() && stream_.write(reply.data(),reply.size(),8000);
        mbedtls_platform_zeroize(reply.data(),reply.size());
        if(!sent) return result_.fault==DesktopHandshakeFault::None?transportFailure():false;
        std::array<std::uint8_t,85> accepted{}; const auto verdictStarted=milliseconds();
        if(!exact(accepted.data(),1,verdictStarted,4000)) return false;
        if(accepted[0]=='X') return refused(verdictStarted,4000);
        if(accepted[0]!='O') return fail(DesktopHandshakeFault::Protocol);
        if(!exact(accepted.data()+1,7,verdictStarted,4000)) return false;
        const auto size=std::uint16_t(accepted[2]) | std::uint16_t(accepted[3])<<8;
        if(size<14 || size>77) return fail(DesktopHandshakeFault::Protocol);
        if(!exact(accepted.data()+8,size,milliseconds(),2000)) return false;
        DesktopAcceptance info;
        if(!parseDesktopAcceptance(accepted.data(),size+8,challenge,prefix,info)) return fail(DesktopHandshakeFault::Protocol);
        if(!current()) return false;
        result_.session=challenge.session; result_.acceptance=info; return true;
    }
    DesktopTransport& stream_;
    const DesktopHandshakeRequest& request_;
    DesktopHandshakeResult result_{};
};
}
DesktopHandshakeResult nativeDesktopHandshake(DesktopTransport& stream,const DesktopHandshakeRequest& request) {
    return Handshake(stream,request).run();
}
} // namespace csos
