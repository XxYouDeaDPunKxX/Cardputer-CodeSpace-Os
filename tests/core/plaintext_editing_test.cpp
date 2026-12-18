#include "csos/local_interaction.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}} while(false)
using namespace csos;
int main() {
    for(bool sensitive:{false,true}) {
        TextEditor editor;char draft[65];
        CHECK(editor.begin("correct-me",draft,sizeof draft,sensitive));
        CHECK(editor.visible());
        for(unsigned i=0;i<3;++i) {
            LocalKey key;key.event={0,Key::Tab,KeyEdge::Down};editor.accept(key);
            CHECK(editor.visible() && std::strcmp(editor.value(),"correct-me")==0);
        }
        LocalKey erase;erase.event={4,Key::Backspace,KeyEdge::Down};editor.accept(erase);
        CHECK(editor.visible() && std::strcmp(editor.value(),"correct-m")==0);
    }
    std::puts("PASS ordinary and sensitive device values stay visible before and after Tab/editing");
}
