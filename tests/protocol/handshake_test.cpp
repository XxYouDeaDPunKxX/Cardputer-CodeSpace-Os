#include "csos/desktop_protocol.hpp"
#include "csos/desktop_auth.hpp"
#include "protocol_fixture.hpp"
#include "mbedtls/md.h"
#include "mbedtls/platform.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <string>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
static void* failAllocation(std::size_t,std::size_t) { return nullptr; }
static std::vector<std::uint8_t> unhex(const char* text) {
    const std::string value(text); CHECK(value.size()%2==0);
    const auto digit=[](char c) { CHECK((c>='0' && c<='9') || (c>='a' && c<='f')); return c<='9'?c-'0':c-'a'+10; };
    std::vector<std::uint8_t> bytes;
    for(std::size_t i=0;i<value.size();i+=2) bytes.push_back(static_cast<std::uint8_t>(digit(value[i])*16+digit(value[i+1])));
    return bytes;
}
int main(int argc,char** argv) {
    // Test-only socket driver invokes the same production codec/SDK proof for
    // an unpredictable challenge received from the real Python host endpoint.
    if(argc>=3) {
        const auto bytes=unhex(argv[2]); DesktopChallenge hello;
        CHECK(parseDesktopChallenge(bytes.data(),bytes.size(),hello));
        if(std::strcmp(argv[1],"reply")==0 && argc==3) {
            DesktopReply reply; CHECK(buildDesktopReply(hello,DesktopRole::Probe,0,7,"fixture-pin",reply));
            for(auto byte:reply) std::printf("%02x",byte);
            std::puts(""); return 0;
        }
        if(std::strcmp(argv[1],"accept")==0 && argc==4) {
            const auto accepted=unhex(argv[3]); DesktopReplyPrefix prefix; DesktopAcceptance result;
            CHECK(makeDesktopReplyPrefix(hello,DesktopRole::Probe,0,7,prefix));
            CHECK(parseDesktopAcceptance(accepted.data(),accepted.size(),hello,prefix,result));
            std::printf("%u %u %s\n",result.width,result.height,result.name); return 0;
        }
        return 2;
    }
    DesktopChallenge hello; CHECK(parseDesktopChallenge(challenge.data(),challenge.size(),hello));
    CHECK(hello.session==0x12345678 && hello.capabilities==127);
    for(std::size_t count=0;count<challenge.size();++count) {
        hello.session=123; CHECK(!parseDesktopChallenge(challenge.data(),count,hello) && !hello.session && !hello.capabilities);
    }
    for(unsigned offset:{0u,4u,5u,26u}) {
        auto bad=challenge; if(offset==5) std::fill(bad.begin()+5,bad.begin()+9,0); else bad[offset]=0xff;
        CHECK(!parseDesktopChallenge(bad.data(),bad.size(),hello));
    }
    CHECK(parseDesktopChallenge(challenge.data(),challenge.size(),hello));
    DesktopReplyPrefix prefix;
    CHECK(makeDesktopReplyPrefix(hello,DesktopRole::Probe,0,7,prefix) && prefix==probe_prefix);
    CHECK(!makeDesktopReplyPrefix(hello,DesktopRole::Probe,1,7,prefix));
    CHECK(!makeDesktopReplyPrefix(hello,DesktopRole::Desktop,1,7,prefix));
    CHECK(!makeDesktopReplyPrefix(hello,DesktopRole::Desktop,3,0,prefix));
    CHECK(!makeDesktopReplyPrefix(hello,static_cast<DesktopRole>(2),3,7,prefix));
    CHECK(!makeDesktopReplyPrefix(hello,DesktopRole::Desktop,128,7,prefix));
    CHECK(makeDesktopReplyPrefix(hello,DesktopRole::Desktop,127,7,prefix));
    CHECK(prefix[5]==1 && prefix[14]==127 && prefix[18]==7 && prefix[10]==0 && prefix[11]==32);
    DesktopReply proof;
    CHECK(buildDesktopReply(hello,DesktopRole::Probe,0,7,"fixture-pin",proof) && proof==probe_reply);
    CHECK(!buildDesktopReply(hello,DesktopRole::Probe,0,7,"",proof));
    CHECK(std::all_of(proof.begin(),proof.end(),[](auto byte){return byte==0;}));
    CHECK(!buildDesktopReply(hello,DesktopRole::Probe,0,7,"bad\nkey",proof));
    CHECK(!buildDesktopReply(hello,DesktopRole::Probe,0,7,nullptr,proof));
    CHECK(buildDesktopReply(hello,DesktopRole::Probe,0,7,"another-pin",proof) && proof!=probe_reply);
    CHECK(mbedtls_platform_set_calloc_free(failAllocation,std::free)==0);
    CHECK(!buildDesktopReply(hello,DesktopRole::Probe,0,7,"fixture-pin",proof));
    CHECK(std::all_of(proof.begin(),proof.end(),[](auto byte){return byte==0;}));
    CHECK(mbedtls_platform_set_calloc_free(std::calloc,std::free)==0);
    CHECK(makeDesktopReplyPrefix(hello,DesktopRole::Probe,0,7,prefix));
    DesktopAcceptance result;
    CHECK(parseDesktopAcceptance(probe_acceptance.data(),probe_acceptance.size(),hello,prefix,result));
    CHECK(result.role==DesktopRole::Probe && result.width==640 && result.height==480
        && result.capabilities==0 && result.attempt==7 && std::strcmp(result.name,"fixture")==0);
    for(std::size_t count=0;count<probe_acceptance.size();++count) {
        result.width=999; result.name[0]='x';
        CHECK(!parseDesktopAcceptance(probe_acceptance.data(),count,hello,prefix,result) && !result.width && !result.name[0]);
    }
    for(unsigned offset:{0u,1u,2u,4u,8u,9u,13u,17u,21u,22u}) {
        auto bad=probe_acceptance;
        if(offset==9) { bad[9]=0; bad[10]=0; } else bad[offset]=0xff;
        CHECK(!parseDesktopAcceptance(bad.data(),bad.size(),hello,prefix,result));
    }
    auto extra=std::vector<std::uint8_t>(probe_acceptance.begin(),probe_acceptance.end()); extra.push_back(0);
    CHECK(!parseDesktopAcceptance(extra.data(),extra.size(),hello,prefix,result));
    // Both exact name boundaries, with literal wire offsets from the contract.
    auto maximum=std::vector<std::uint8_t>(probe_acceptance.begin(),probe_acceptance.begin()+22);
    maximum[2]=77; maximum[21]=63; maximum.insert(maximum.end(),63,'z');
    CHECK(parseDesktopAcceptance(maximum.data(),maximum.size(),hello,prefix,result) && result.name[62]=='z' && !result.name[63]);
    maximum.resize(22); maximum[2]=14; maximum[21]=0;
    CHECK(parseDesktopAcceptance(maximum.data(),maximum.size(),hello,prefix,result) && !result.name[0]);
    // Independent RFC4231 case1 checks the actual pinned crypto built for replay.
    const unsigned char key[20]={11,11,11,11,11,11,11,11,11,11,11,11,11,11,11,11,11,11,11,11};
    unsigned char mac[32]{};
    CHECK(mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256),key,sizeof key,
        reinterpret_cast<const unsigned char*>("Hi There"),8,mac)==0);
    CHECK(std::equal(mac,mac+32,rfc_mac.begin()));
    std::puts("Paired codec: challenge/reply/proof/acceptance/truncation validation passed with actual pinned SDK HMAC.");
}
