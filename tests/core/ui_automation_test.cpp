#include "csos/ui_automation.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
static UiAutomationRequest read(UiAutomationParser& parser,const std::string& line) {
    UiAutomationRequest result;unsigned records=0;
    for(char byte:line)if(parser.feed(byte,result))++records;
    CHECK(records==1);return result;
}
int main() {
    UiAutomationParser parser;
    auto query=read(parser,"T1 1 0 0\n");CHECK(query.valid && query.sequence==1 && query.operation==0);
    auto down=read(parser,"T1 4294967295 1 55\n");CHECK(down.valid && down.key==55 && down.operation==1);
    CHECK(read(parser,"T1 2 2 0\r\n").valid);
    for(const char* line:{"T1 0 0 0\n","T1 4294967296 0 0\n","T1 3 3 0\n","T1 3 1 56\n",
                          "T1 -1 0 0\n","T1 4 0 0 extra\n","other\n","T1 1 0\n"})
        CHECK(!read(parser,line).valid);
    CHECK(!read(parser,std::string(100,'x')+"\n").valid);
    CHECK(read(parser,"T1 7 0 0\n").valid);
    UiAutomationInput input;
    KeypadSample key;
    CHECK(input.apply({true,1,1,43},key) && key.kind==KeypadKind::Pressed && key.column==1 && key.row==3);
    CHECK(!input.apply({true,2,1,43},key));
    CHECK(input.apply({true,3,2,43},key) && key.kind==KeypadKind::Released);
    CHECK(!input.apply({true,4,2,43},key));
    CHECK(input.apply({true,5,0,0},key) && key.kind==KeypadKind::Empty);
    std::puts("PASS bounded UI test protocol, fragmented/overflow/malformed input and held-key down/up rules");
}
