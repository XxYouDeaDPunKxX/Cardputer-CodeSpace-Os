#pragma once
#include "csos/guide.hpp"
#include <cstring>
namespace csos {
// Source word wrap, with bounded line storage and measured long-word splitting.
template<class Emit> bool wrapText(const char* cursor,bool small,unsigned limit,GuideMeasure measure,Emit emit) {
    char line[64]{};unsigned used=0;
    while(*cursor) {
        while(*cursor==' ')++cursor;
        if(!*cursor)break;
        const char* end=cursor;while(*end && *end!=' ')++end;
        const auto count=std::size_t(end-cursor);
        if(used) {
            if(used+1+count<sizeof line) {
                line[used]=' ';std::memcpy(line+used+1,cursor,count);line[used+1+count]=0;
                if(measure(line,small)<=limit){used+=1+unsigned(count);cursor=end;continue;}
            }
            line[used]=0;if(!emit(line))return false;used=0;line[0]=0;
        }
        while(cursor<end) {
            line[used]=*cursor;line[used+1]=0;
            if(measure(line,small)>limit) {
                line[used]=0;if(!used || !emit(line))return false;used=0;continue;
            }
            ++used;++cursor;
            if(used==sizeof line-1 && cursor<end) {if(!emit(line))return false;used=0;line[0]=0;}
        }
    }
    return !used || emit(line);
}
}
