#include "csos/text_copy.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do {if(!(x))std::exit(1);}while(false)
int main() {
    struct {char before='L';char value[4]{};char after='R';} text;
    csos::copyText(text.value,"network");
    CHECK(std::memcmp(text.value,"net\0",4)==0 && text.before=='L' && text.after=='R');
    csos::copyText(text.value,"a");
    CHECK(std::memcmp(text.value,"a\0\0\0",4)==0);
    csos::copyText(text.value,nullptr);
    CHECK(std::memcmp(text.value,"\0\0\0\0",4)==0);
    char smallest[1]={'X'};csos::copyText(smallest,"value");CHECK(smallest[0]==0);
    std::puts("PASS bounded text copy: terminated truncation, deterministic padding, null and one-byte capacity; adjacent storage intact");
}
