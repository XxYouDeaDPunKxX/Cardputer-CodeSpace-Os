#include "csos/desktop_protocol.hpp"
#include "desktop_record_fixtures.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#define CHECK(expression) do { if(!(expression)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expression); std::exit(1); } } while(false)
using namespace csos;
constexpr DesktopRecordContext context{0x12345678,255};
static bool image(std::uint8_t kind) { return kind=='T' || kind=='J'; }
static bool valid(const DesktopRecordHeader& header,const std::vector<std::uint8_t>& body,DesktopRecordDirection direction) {
    if(direction==DesktopRecordDirection::FromHost && image(header.kind)) {
        DesktopImageRecord info;
        return body.size()==header.size && body.size()>=12 && parseDesktopImageHeader(header,body.data(),12,context,info);
    }
    return validateDesktopSmallRecord(header,body.data(),body.size(),direction,context);
}
int main() {
    for(const auto& fixture:csos_test::records) {
        const auto direction=fixture.fromHost?DesktopRecordDirection::FromHost:DesktopRecordDirection::ToHost;
        DesktopRecordHeader header;
        CHECK(parseDesktopRecordHeader(fixture.header.data(),8,direction,context,header));
        CHECK(header.kind==fixture.kind && header.size==fixture.payload.size() && header.session==0x12345678);
        std::array<std::uint8_t,8> bytes;
        CHECK(makeDesktopRecordHeader(fixture.kind,fixture.payload.size(),direction,context,bytes) && bytes==fixture.header);
        CHECK(valid(header,fixture.payload,direction));
        for(unsigned size=0;size<8;++size) {
            header.session=123; CHECK(!parseDesktopRecordHeader(bytes.data(),size,direction,context,header) && !header.session);
        }
        for(unsigned offset:{1u,4u}) {
            auto malformed=bytes; malformed[offset]^=1;
            CHECK(!parseDesktopRecordHeader(malformed.data(),8,direction,context,header));
        }
        CHECK(!makeDesktopRecordHeader(fixture.kind,65536,direction,context,bytes));
        CHECK(std::all_of(bytes.begin(),bytes.end(),[](auto byte){return byte==0;}));
        CHECK(!makeDesktopRecordHeader(fixture.kind,fixture.payload.size(),direction,{0,127},bytes));
        CHECK(!makeDesktopRecordHeader(fixture.kind,fixture.payload.size(),direction,{0x12345678,0},bytes));
    }
    const auto small=[](char kind,std::vector<std::uint8_t> body,DesktopRecordDirection direction=DesktopRecordDirection::ToHost,
        DesktopRecordContext selected=context) {
        const DesktopRecordHeader header{static_cast<std::uint8_t>(kind),static_cast<std::uint16_t>(body.size()),selected.session};
        return validateDesktopSmallRecord(header,body.data(),body.size(),direction,selected);
    };
    CHECK(small('c',{2,0,0,0,0,0,0,0}) && small('c',{1,0,0,0,1,0,0,0}));
    CHECK(!small('c',{1,0,0,0,0,0,0,0}) && !small('c',{2,0,0,0,1,0,0,0}));
    CHECK(!small('c',{2,0,0,0,0,0,0,0},DesktopRecordDirection::ToHost,{context.session,127}));
    CHECK(!small('K',{2,'a'}) && !small('K',{1,0}) && !small('K',{1,127}));
    CHECK(!small('B',{3,1}) && !small('B',{0,2}) && !small('Q',{3}) && !small('U',{2}));
    CHECK(!small('A',{0,0,0,0}) && !small('D',{1,0,0,0,64,1,0,0,0}));
    CHECK(!small('V',{1,0,0,0,33,0,0,0}) && !small('u',{1,0,0,0,1}));
    CHECK(!small('M',{13},DesktopRecordDirection::FromHost));
    CHECK(!small('M',{0,99},DesktopRecordDirection::FromHost));
    CHECK(!small('M',{1,33},DesktopRecordDirection::FromHost));
    CHECK(!small('i',{1,0,2,0,4},DesktopRecordDirection::FromHost));
    for(const auto& fixture:csos_test::records) {
        if(fixture.fromHost && fixture.kind=='F') {
            for(unsigned offset:{0u,4u,7u,8u,9u,10u}) {
                auto bad=fixture.payload;
                if(offset==0) std::fill(bad.begin(),bad.begin()+4,0);
                else if(offset==4) { bad[4]=0; bad[5]=0; }
                else bad[offset]=offset==8?3:offset==10?128:0;
                CHECK(!small('F',bad,DesktopRecordDirection::FromHost));
            }
            auto frame=fixture.payload; frame[10]=0;
            CHECK(small('F',frame,DesktopRecordDirection::FromHost,{0x12345678,3}));
            frame[10]=2; CHECK(!small('F',frame,DesktopRecordDirection::FromHost,{0x12345678,3}));
        }
        if(fixture.fromHost && image(fixture.kind)) {
            const DesktopRecordHeader header{fixture.kind,static_cast<std::uint16_t>(fixture.payload.size()),context.session};
            for(unsigned change=0;change<4;++change) {
                auto bad=fixture.payload;
                if(change==0) { bad[0]=64; bad[1]=1; }
                if(change==1) { bad[4]=0; bad[5]=0; }
                if(change==2) ++bad[8];
                if(change==3) { bad[6]=241; bad[7]=0; }
                DesktopImageRecord info; info.width=999;
                CHECK(!parseDesktopImageHeader(header,bad.data(),12,context,info) && !info.width && !info.encodedBytes);
            }
        }
    }
    std::array<std::uint8_t,8> bytes;
    CHECK(!makeDesktopRecordHeader('O',14,DesktopRecordDirection::FromHost,context,bytes));
    CHECK(!makeDesktopRecordHeader('T',8205,DesktopRecordDirection::FromHost,context,bytes));
    CHECK(makeDesktopRecordHeader('T',8204,DesktopRecordDirection::FromHost,context,bytes));
    CHECK(!makeDesktopRecordHeader('D',9,DesktopRecordDirection::ToHost,{0x12345678,3},bytes));
    CHECK(!makeDesktopRecordHeader('a',1,DesktopRecordDirection::ToHost,{0x12345678,3},bytes));
    std::puts("Desktop record codec:33 shared source-kind fixtures and malformed/identity/capability/value/geometry boundaries passed.");
}
