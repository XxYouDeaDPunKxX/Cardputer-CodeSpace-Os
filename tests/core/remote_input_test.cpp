#include <cstdio>
#include <cstdlib>
#include "csos/remote_input.hpp"
#include <cstring>
#include <string>
#include <vector>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); std::exit(1); } } while(false)
using namespace csos;
struct Port final : RemoteInputPort {
    RemoteInputContext facts{true,false,false,true,false,7,15,1,3,false};
    DesktopUplink queue{{0x12345678,15}};
    std::vector<LocalKey> keys;
    std::vector<ControlGesture::Action> gestures;
    RemoteInputContext context() const override { return facts; }
    DesktopUplinkResult enqueue(std::uint8_t kind,const std::uint8_t* p,std::size_t n,std::uint32_t t) override {
        return queue.enqueue({kind,static_cast<std::uint16_t>(n),0x12345678},p,n,t);
    }
    void local(const LocalKey& key) override { keys.push_back(key); }
    void gesture(ControlGesture::Action action) override {
        gestures.push_back(action);
        if(action==ControlGesture::Open) facts.local=true;
        if(action==ControlGesture::Close) facts.local=false;
    }
    std::vector<std::string> take() {
        std::uint8_t bytes[1400]; auto size=queue.batch(bytes,sizeof bytes,1000);
        std::vector<std::string> records;
        for(std::size_t at=0;at<size;) {
            DesktopRecordHeader h;
            CHECK(parseDesktopRecordHeader(bytes+at,8,DesktopRecordDirection::ToHost,{0x12345678,15},h));
            CHECK(validateDesktopSmallRecord(h,bytes+at+8,h.size,DesktopRecordDirection::ToHost,{0x12345678,15}));
            records.emplace_back(1,char(h.kind)); records.back().append(reinterpret_cast<char*>(bytes+at+8),h.size);
            at+=8+h.size;
        }
        return records;
    }
};
void edge(RemoteInput& input,Key key,bool down,unsigned at) { input.update({0,key,down?KeyEdge::Down:KeyEdge::Up},at); }
std::string key(const char* name,bool down) { return std::string("K")+char(down)+name; }
void control(RemoteInput& input) { edge(input,Key::Option,true,10); edge(input,Key::Option,false,11); }
unsigned scenarios;
void pass(const char* s) { ++scenarios; std::printf("PASS %s\n",s); }
int main() {
    {
        // The real uplink must classify from acquisition times, even when App
        // delivery/confirmation is later; enqueue freshness still uses App now.
        Port p;RemoteInput input(p);input.sessionStarted();input.contact({},0);
        input.contact({true,20,30,false,100,true},200);
        input.contact({false,0,0,false,600,true},900);
        const auto records=p.take();
        CHECK(records.size()==1 && records[0][0]=='D' && records[0].back()==0);
        pass("acquisition time, not delayed App delivery, classifies touch click");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        input.contact({},0); // Observe release after session cancellation.
        input.contact({true,20,30,false},1); p.facts.frame=8;
        input.contact({},2); auto records=p.take();
        CHECK(records.size()==1 && records[0]==std::string("D\7\0\0\0\24\0\36\0\0",10));
        input.contact({true,20,30,false},3); edge(input,Key::Option,true,4);
        input.contact({false,0,0,true},5); input.contact({true,20,30,false},605);
        CHECK(p.take().empty()); input.contact({},606); edge(input,Key::Option,false,607);
        input.contact({},608); input.contact({true,21,31,false},609); input.contact({},610);
        CHECK(p.take().size()==1);
        pass("filtered contact keeps initial frame and Opt cancellation survives median acquisition");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); input.contact({},0);
        edge(input,Key::Control,true,1); edge(input,Key::Control,false,2);
        input.contact({true,20,30,false},3); input.contact({true,20,30,false},603);
        auto records=p.take(); CHECK(records.size()==3 && records[0]==key("ctrl",true) &&
            records[1][0]=='D' && records[1].back()==1 && records[2]==key("ctrl",false));
        input.contact({},604); CHECK(p.take().empty());
        for(unsigned block=0;block<5;++block) {
            input.contact({true,20,30,false},700);
            if(block==0)p.facts.local=true;
            if(block==1)p.facts.dark=true;
            if(block==2)p.facts.ready=false;
            if(block==3)p.facts.capabilities&=~DesktopTouch;
            if(block==4)input.sessionStopped();
            input.contact({true,20,30,false},701);
            p.facts.local=p.facts.dark=false; p.facts.ready=true;p.facts.capabilities|=DesktopTouch;
            if(block==4)input.sessionStarted();
            input.contact({true,20,30,false},1400);input.contact({},1401);
            CHECK(p.take().empty());
        }
        pass("filtered long touch uses existing modifiers and cannot survive local dark readiness capability or session loss");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input);
        CHECK(input.snapshot().mode==RemoteMode::Control);
        edge(input,Key::Fn,true,12); edge(input,Key::Fn,false,13);
        input.sessionStopped(); input.sessionStarted();
        CHECK(input.snapshot().mode==RemoteMode::Type && input.snapshot().fn);
        edge(input,Key::F,true,14); edge(input,Key::F,false,15);
        CHECK(p.take()==std::vector<std::string>({key("f",true),key("f",false)}));
        pass("each source runSession starts Type while retaining the existing Fn latch");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::F,true,1); edge(input,Key::F,false,2);
        CHECK(p.take()==std::vector<std::string>({key("f",true),key("f",false)}));
        CHECK(!input.snapshot().window);
        p.facts.local=true; edge(input,Key::F,true,3); edge(input,Key::F,false,4);
        CHECK(p.take().empty() && !input.snapshot().window);
        CHECK(p.keys.front().text=='f');
        pass("F is ordinary typing in Type and local text in menus; window move exists only in Control");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::Digit1,true,1); edge(input,Key::Fn,true,2); edge(input,Key::Digit1,false,3);
        edge(input,Key::Digit1,true,4); edge(input,Key::Fn,false,5); edge(input,Key::Fn,true,6); edge(input,Key::Digit1,false,7);
        CHECK(p.take()==std::vector<std::string>({key("1",true),key("1",false),key("f1",true),key("f1",false)}));
        pass("actual press name survives later Fn changes and matching release");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::Control,true,1); edge(input,Key::Control,false,2); CHECK(p.take().empty());
        edge(input,Key::A,true,3); edge(input,Key::A,false,4);
        CHECK(p.take()==std::vector<std::string>({key("ctrl",true),key("a",true),key("a",false),key("ctrl",false)}));
        edge(input,Key::Alt,true,5); edge(input,Key::Alt,false,6);
        edge(input,Key::Alt,true,7); edge(input,Key::Alt,false,8);
        edge(input,Key::B,true,9); edge(input,Key::B,false,10);
        CHECK(p.take()==std::vector<std::string>({key("b",true),key("b",false)}));
        pass("pending modifiers precede action and second unused tap cancels latch");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::Case,true,1); edge(input,Key::Case,false,100);
        CHECK(input.snapshot().uppercase);
        edge(input,Key::B,true,101); edge(input,Key::B,false,102);
        CHECK(p.take()==std::vector<std::string>({key("shift",true),key("shift",false),key("shift",true),key("b",true),key("b",false),key("shift",false)}));
        pass("unused Aa tap toggles uppercase while preserving explicit Shift lifetime");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::Case,true,1); edge(input,Key::C,true,2); edge(input,Key::Case,false,3); edge(input,Key::C,false,4);
        CHECK(!input.snapshot().uppercase);
        CHECK(p.take()==std::vector<std::string>({key("shift",true),key("c",true),key("shift",false),key("c",false)}));
        pass("used Aa cannot become an uppercase tap and held Shift follows its physical release");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::A,true,0xfffffff0u); input.update({},434); CHECK(p.take()==std::vector<std::string>({key("a",true)}));
        input.update({},435); input.update({},474); input.update({},475); edge(input,Key::A,false,476);
        CHECK(p.take()==std::vector<std::string>({key("a",true),key("a",true),key("a",false)}));
        pass("typematic preserves greater-than450 then40ms with wrap-safe elapsed time");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input);
        edge(input,Key::Enter,true,20); edge(input,Key::Option,true,30); edge(input,Key::Enter,false,31); edge(input,Key::Option,false,32);
        CHECK(p.take().empty()); CHECK(input.snapshot().mode==RemoteMode::Type);
        edge(input,Key::Option,true,100); input.update({},1099); CHECK(!p.facts.local);
        input.update({},1100); CHECK(p.facts.local); edge(input,Key::Option,false,1101);
        edge(input,Key::A,true,1102); CHECK(p.take().empty() && p.keys.back().text=='a');
        edge(input,Key::Option,true,1103); edge(input,Key::Option,false,1104); CHECK(!p.facts.local);
        CHECK(p.facts.inSession); pass("Opt cancels click before release and timers open HUD without closing session");
    }
    {
        Port p; p.facts.inSession=false; p.facts.local=p.facts.editor=true;
        RemoteInput input(p); edge(input,Key::Option,true,1); edge(input,Key::Option,false,2);
        CHECK(p.gestures.empty() && p.keys.front().event.key==Key::Option);
        edge(input,Key::A,true,3); p.facts={true,false,false,true,false,7,15,1,3,false}; input.sessionStarted();
        input.update({},4); edge(input,Key::A,false,5); CHECK(p.take().empty());
        p.facts.ready=false; edge(input,Key::B,true,6); edge(input,Key::B,false,7); CHECK(p.take().empty());
        p.facts.ready=true; input.update({3,Key::C,KeyEdge::Down},8); CHECK(p.take().empty());
        edge(input,Key::A,true,9); CHECK(p.take()==std::vector<std::string>({key("a",true)}));
        pass("editor Opt is immediate and held-entry first-image foreign-source gates never replay input");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input);
        edge(input,Key::Enter,true,20); edge(input,Key::Enter,false,619);
        edge(input,Key::Enter,true,700); edge(input,Key::Enter,false,1300);
        edge(input,Key::Space,true,1400); edge(input,Key::Space,false,1401);
        CHECK(input.snapshot().drag); edge(input,Key::Space,true,1402); CHECK(!input.snapshot().drag);
        CHECK(p.take()==std::vector<std::string>({std::string("B\0\1",3),std::string("B\0\0",3),std::string("B\1\1",3),std::string("B\1\0",3),std::string("B\0\1",3),std::string("B\0\0",3)}));
        pass("Control Enter short and600ms right click plus Space drag keep source bindings");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input); edge(input,Key::Case,true,12);
        edge(input,Key::Period,true,20); auto first=p.take(); CHECK(first.size()==1 && first[0][0]=='M');
        const std::uint8_t motion[]{1,0,0,0};
        for(unsigned n=0;n<12;++n) CHECK(p.enqueue('M',motion,4,21)==DesktopUplinkResult::Queued);
        input.update({},120); CHECK(!input.failed()); CHECK(p.take().size()==12);
        input.update({},220); auto moved=p.take(); CHECK(moved.size()==1 && moved[0]==std::string("M\0\0\34\0",5));
        pass("precise pointer uses eighths and retained displacement survives real motion pressure");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input);
        edge(input,Key::LeftBracket,true,20); input.update({},370); CHECK(p.take()==std::vector<std::string>({std::string("W\1\0",3)}));
        input.update({},371); input.update({},440); input.update({},441);
        CHECK(p.take()==std::vector<std::string>({std::string("W\1\0",3),std::string("W\1\0",3)}));
        edge(input,Key::E,true,450); auto pan=p.take(); CHECK(pan.size()==1 && pan[0]==std::string("V\7\0\0\0\0\0\340\377",9));
        pass("scroll repeats retain350/70 and frame-associated pan carries source32-pixel delta");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input); edge(input,Key::F,true,20);
        CHECK(input.snapshot().window);
        CHECK(p.take()==std::vector<std::string>({key("alt",true),key("f7",true),key("f7",false),key("alt",false)}));
        edge(input,Key::Semicolon,true,21); edge(input,Key::Semicolon,false,22); edge(input,Key::Enter,true,23);
        CHECK(p.take()==std::vector<std::string>({key("up",true),key("up",false),key("enter",true),key("enter",false)}));
        CHECK(!input.snapshot().window); pass("Control F window move uses source Alt-F7 and real arrow/finish keys");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        edge(input,Key::Control,true,1); edge(input,Key::Control,false,2);
        CHECK(input.touch(7,10,20,0,3)); auto sent=p.take();
        CHECK(sent==std::vector<std::string>({key("ctrl",true),std::string("D\7\0\0\0\12\0\24\0\0",10),key("ctrl",false)}));
        p.facts.local=true; CHECK(!input.touch(7,10,20,0,4)); p.facts.local=false;
        p.facts.dark=true; CHECK(!input.touch(7,10,20,0,5)); p.facts.dark=false;
        p.facts.capabilities=3; CHECK(!input.touch(7,10,20,0,6));
        pass("completed touch retains presented-frame identity and source modifiers with local/blank/cap guards");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        const std::uint8_t ack[]{1,0,0,0};
        for(unsigned n=0;n<16;++n) CHECK(p.enqueue('A',ack,4,0)==DesktopUplinkResult::Queued);
        edge(input,Key::A,true,1); CHECK(input.failed()); edge(input,Key::B,true,2); CHECK(p.take().empty());
        input.sessionStopped(); CHECK(input.failed()); pass("essential transition overflow is sticky and never fabricates successful input");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); edge(input,Key::Fn,true,1);
        const struct { Key code; const char* name; } extended[]{
            {Key::Semicolon,"up"},{Key::Period,"down"},{Key::Comma,"left"},{Key::Slash,"right"},
            {Key::Grave,"esc"},{Key::Backspace,"delete"},{Key::Digit1,"f1"},{Key::Digit2,"f2"},
            {Key::Digit3,"f3"},{Key::Digit4,"f4"},{Key::Digit5,"f5"},{Key::Digit6,"f6"},
            {Key::Digit7,"f7"},{Key::Digit8,"f8"},{Key::Digit9,"f9"},{Key::Digit0,"f10"},
            {Key::Minus,"f11"},{Key::Equal,"f12"},{Key::LeftBracket,"page_up"},{Key::RightBracket,"page_down"},
            {Key::H,"home"},{Key::E,"end"},{Key::I,"insert"},{Key::P,"print_screen"},{Key::M,"menu"}};
        unsigned at=2;
        for(const auto& item:extended) {
            edge(input,item.code,true,at++); edge(input,item.code,false,at++);
            CHECK(p.take()==std::vector<std::string>({key(item.name,true),key(item.name,false)}));
        }
        pass("all25 source Fn extended keys produce their actual canonical press and release names");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted();
        input.superKey(true,1); edge(input,Key::X,true,2); edge(input,Key::X,false,3); input.superKey(false,4);
        CHECK(p.take()==std::vector<std::string>({key("cmd",true),key("x",true),key("x",false),key("cmd",false),key("cmd",true),key("cmd",false)}));
        edge(input,Key::Fn,true,5); edge(input,Key::Tab,true,6); edge(input,Key::Tab,false,7); CHECK(p.take().empty());
        edge(input,Key::B,true,8); edge(input,Key::B,false,9);
        CHECK(p.take()==std::vector<std::string>({key("cmd",true),key("b",true),key("b",false),key("cmd",false)}));
        pass("existing Super menu tap next and physical Fn-Tab preserve one-shot modifier lifetime");
    }
    {
        Port p; RemoteInput input(p); input.sessionStarted(); control(input);
        edge(input,Key::Control,true,20); edge(input,Key::Backslash,true,21); edge(input,Key::Control,false,22);
        CHECK(p.take()==std::vector<std::string>({key("ctrl",true),std::string("B\1\1",3)}));
        edge(input,Key::Backslash,false,23);
        CHECK(p.take()==std::vector<std::string>({std::string("B\1\0",3),key("ctrl",false)}));
        edge(input,Key::Quote,true,24); edge(input,Key::Quote,false,25);
        CHECK(p.take()==std::vector<std::string>({std::string("B\2\1",3),std::string("B\2\0",3)}));
        edge(input,Key::Control,true,26); edge(input,Key::Control,false,27);
        edge(input,Key::Space,true,28); edge(input,Key::Space,false,29);
        CHECK(input.snapshot().held==1); // Source HUD includes drag's retained modifier mask.
        input.cancel(30);
        CHECK(p.take()==std::vector<std::string>({key("ctrl",true),std::string("B\0\1",3),std::string("B\0\0",3),key("ctrl",false)}));
        CHECK(!input.snapshot().drag && !input.snapshot().held && !input.snapshot().pending);
        pass("right middle and modified drag retain source button and modifier release ordering");
    }
    {
        Port p;RemoteInput input(p);input.sessionStarted();CHECK(!input.physicalPressed());
        edge(input,Key::A,true,1);edge(input,Key::Control,true,2);CHECK(input.physicalPressed()==2);
        edge(input,Key::A,true,3);input.update({1,Key::B,KeyEdge::Down},4);
        input.update({0,Key::None,KeyEdge::Down},5);CHECK(input.physicalPressed()==2);
        edge(input,Key::A,false,6);CHECK(input.physicalPressed()==1);
        input.update({0,Key::None,KeyEdge::Reset},7);CHECK(!input.physicalPressed());
        pass("const physical count observes the existing held mask without duplicate/source/invalid changes");
    }
    std::printf("Remote physical input: %u source-policy and actual uplink scenarios passed.\n",scenarios);
}
