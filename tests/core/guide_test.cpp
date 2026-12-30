#include "csos/guide.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
using namespace csos;
static unsigned width(const char* text,bool) {return unsigned(std::strlen(text)*8);}
static LocalKey press(Key value){LocalKey key;key.event={0,value,KeyEdge::Down};return key;}
int main() {
    Guide absent;CHECK(!absent.open(false));
    for(bool small:{false,true}) {
        Guide guide(width);CHECK(guide.open(small));
        for(unsigned topic=0;topic<13;++topic) {
            static constexpr unsigned sourceOperations[]{5,5,4,5,6,5,5,5,5,5,4,6,5};
            const auto* content=guideTopic(topic);CHECK(content && content->title && guide.view().topic==topic);
            const auto parts=guide.view().parts;CHECK(parts && parts<128);
            unsigned item=0;std::string collected;
            for(unsigned part=0;part<parts;++part) {
                const auto shown=guide.view();CHECK(shown.inSession==small && shown.part==part && shown.rows>0 && shown.rows<=(small?2u:4u));
                CHECK(std::strcmp(shown.title,content->title)==0);
                if(collected.size() && std::strcmp(shown.command,content->items[item].command)!=0) {
                    CHECK(collected==content->items[item].text);collected.clear();++item;
                }
                CHECK(std::strcmp(shown.command,content->items[item].command)==0);
                for(unsigned row=0;row<shown.rows;++row) {
                    CHECK(std::strlen(shown.lines[row])<64 && width(shown.lines[row],small)<=(small?194u:292u));
                    if(!collected.empty())collected+=' ';
                    collected+=shown.lines[row];
                }
                guide.accept(press(Key::Enter),shown);
            }
            CHECK(collected==content->items[item].text && item+1==sourceOperations[topic] && !content->items[item+1].command);
            CHECK(!guide.view().part);const auto old=guide.view();guide.accept(press(Key::Period),old);
            CHECK(guide.view().topic==(topic+1)%13 && !guide.view().part);
            const auto current=guide.view();guide.accept(press(Key::Enter),old);
            CHECK(guide.view().revision==current.revision);
        }
        guide.accept(press(Key::Semicolon),guide.view());CHECK(guide.view().topic==12);
        guide.accept(press(Key::Comma),guide.view());CHECK(guide.view().part==guide.view().parts-1);
        guide.close();CHECK(!guide.view().revision && guide.open(small) && !guide.view().topic && !guide.view().part);
    }
    CHECK(!guideTopic(13));
    std::puts("PASS complete13 source guide topics, all paragraph tails, measured two-screen pagination, wrap, stale views and reopen");
}
