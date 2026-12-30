#include "csos/ui_automation.hpp"
#include <charconv>
#include <cstring>

namespace csos {
bool UiAutomationParser::feed(char byte,UiAutomationRequest& out) {
    if(byte!='\n') {
        if(used_<sizeof line_-1)line_[used_++]=byte;
        else overflow_=true;
        return false;
    }
    out={};const char* cursor=line_;const char* end=line_+used_;
    if(used_ && end[-1]=='\r')--end;
    bool valid=!overflow_ && end-cursor>=3 && std::memcmp(cursor,"T1 ",3)==0;
    cursor+=valid?3:0;
    std::uint32_t fields[3]{};
    for(unsigned i=0;i<3 && valid;++i) {
        const auto result=std::from_chars(cursor,end,fields[i]);
        valid=result.ec==std::errc{} && result.ptr!=cursor;
        cursor=result.ptr;
        if(i<2) {valid=valid && cursor<end && *cursor==' ';if(valid)++cursor;}
    }
    valid=valid && cursor==end && fields[0] && fields[1]<=2 &&
        (fields[1]==0?fields[2]==0:fields[2]<56);
    if(valid)out={true,fields[0],fields[1],fields[2]};
    used_=0;overflow_=false;return true;
}
bool UiAutomationInput::apply(const UiAutomationRequest& request,KeypadSample& out) {
    out={KeypadKind::Empty};
    if(!request.valid || request.operation>2 || (request.operation && request.key>=56))return false;
    if(!request.operation)return true;
    const auto bit=std::uint64_t{1}<<request.key;
    const bool down=request.operation==1;
    if(down==bool(held_&bit))return false;
    if(down)held_|=bit;else held_&=~bit;
    out={down?KeypadKind::Pressed:KeypadKind::Released,
        static_cast<std::uint8_t>(request.key%14),static_cast<std::uint8_t>(request.key/14)};
    return true;
}
}
