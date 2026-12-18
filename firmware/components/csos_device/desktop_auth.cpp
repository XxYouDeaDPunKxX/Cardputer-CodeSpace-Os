#include "csos/desktop_auth.hpp"
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"
#include <algorithm>
namespace csos {
bool buildDesktopReply(const DesktopChallenge& challenge,DesktopRole role,std::uint32_t requested,
    std::uint32_t attempt,const char* pin,DesktopReply& out) {
    out={}; DesktopReplyPrefix prefix;
    if(!pin || !pin[0] || !makeDesktopReplyPrefix(challenge,role,requested,attempt,prefix)) return false;
    std::size_t length=0;
    while(length<65 && pin[length]) {
        const auto byte=static_cast<unsigned char>(pin[length]);
        if(byte<32 || byte>126) return false;
        ++length;
    }
    if(length>64) return false;
    std::array<std::uint8_t,51> transcript{};
    std::copy(challenge.bytes.begin(),challenge.bytes.end(),transcript.begin());
    std::copy(prefix.begin(),prefix.end(),transcript.begin()+29);
    std::copy(prefix.begin(),prefix.end(),out.begin());
    const auto* algorithm=mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    const bool ok=algorithm && mbedtls_md_hmac(algorithm,reinterpret_cast<const unsigned char*>(pin),length,
        transcript.data(),transcript.size(),out.data()+22)==0;
    mbedtls_platform_zeroize(transcript.data(),transcript.size());
    if(!ok) mbedtls_platform_zeroize(out.data(),out.size());
    return ok;
}
} // namespace csos
