#include "csos/remote_input.hpp"
#include <algorithm>
#include <cstring>
namespace csos {
namespace {
std::uint64_t bit(Key key) { return std::uint64_t{1}<<static_cast<unsigned>(key); }
const char* modifier(unsigned bit) { return bit==1?"ctrl":bit==2?"alt":bit==4?"shift":"cmd"; }
const char* named(Key key,bool fn) {
    if(fn) switch(key) {
    case Key::Semicolon:return "up"; case Key::Period:return "down"; case Key::Comma:return "left"; case Key::Slash:return "right";
    case Key::Grave:return "esc"; case Key::Backspace:return "delete";
    case Key::Digit1:return "f1"; case Key::Digit2:return "f2"; case Key::Digit3:return "f3";
    case Key::Digit4:return "f4"; case Key::Digit5:return "f5"; case Key::Digit6:return "f6";
    case Key::Digit7:return "f7"; case Key::Digit8:return "f8"; case Key::Digit9:return "f9";
    case Key::Digit0:return "f10"; case Key::Minus:return "f11"; case Key::Equal:return "f12";
    case Key::LeftBracket:return "page_up"; case Key::RightBracket:return "page_down";
    case Key::H:return "home"; case Key::E:return "end"; case Key::I:return "insert";
    case Key::P:return "print_screen"; case Key::M:return "menu"; default:break;
    }
    switch(key) {
    case Key::Backspace:return "backspace"; case Key::Tab:return "tab";
    case Key::Enter:return "enter"; case Key::Space:return "space"; default:return nullptr;
    }
}
int direction(Key key) {
    return key==Key::Semicolon?0:key==Key::Period?1:key==Key::Comma?2:key==Key::Slash?3:-1;
}
void word(std::uint8_t* p,int value) { p[0]=static_cast<std::uint8_t>(value); p[1]=static_cast<std::uint8_t>(static_cast<std::uint16_t>(value)>>8); }
void frameBytes(std::uint8_t* p,std::uint32_t frame) { for(unsigned i=0;i<4;++i) p[i]=static_cast<std::uint8_t>(frame>>(i*8)); }
}
bool RemoteInput::ready() const {
    const auto c=port_.context(); return active_ && c.inSession && c.ready && c.frame && !failed_;
}
bool RemoteInput::send(std::uint8_t kind,const std::uint8_t* p,std::size_t n,bool motion) {
    if(!active_) return false;
    const auto result=port_.enqueue(kind,p,n,now_);
    if(result==DesktopUplinkResult::Queued) return true;
    if(!motion || result!=DesktopUplinkResult::Busy) failed_=true;
    return false;
}
void RemoteInput::key(const char* name,bool down) {
    std::uint8_t payload[23]; const auto size=std::strlen(name);
    if(size>22) { failed_=true; return; }
    payload[0]=down; std::memcpy(payload+1,name,size); send('K',payload,size+1);
}
void RemoteInput::button(std::uint8_t b,bool down) { const std::uint8_t p[]{b,std::uint8_t(down)}; send('B',p,2); }
void RemoteInput::wheel(int delta) { const std::uint8_t p[]{std::uint8_t(delta),0}; send('W',p,2); }
void RemoteInput::zoom(int delta) { const std::uint8_t p[]{std::uint8_t(delta)}; send('Z',p,1); }
void RemoteInput::pan(int x,int y) {
    const auto c=port_.context();
    if(!ready() || !(c.capabilities&DesktopPan) || !c.zoom || state_.drag || (!x&&!y)) return;
    std::uint8_t p[8]; frameBytes(p,c.frame); word(p+4,x); word(p+6,y); send('V',p,8);
}
void RemoteInput::ensureMods(std::uint8_t mask) {
    for(unsigned b=1;b<=8;b<<=1) if((mask&b) && !(remoteMods_&b)) { key(modifier(b),true); remoteMods_|=b; }
}
void RemoteInput::releaseMods() {
    unsigned wanted=(state_.drag?dragMods_:0)|(state_.held&4);
    for(const auto& a:actions_) {
        if(a.kind==Kind::Modifier && a.used) wanted|=a.arg;
        if(a.kind==Kind::Key || a.kind==Kind::Button) wanted|=a.mods;
    }
    for(unsigned b=1;b<=8;b<<=1) if((remoteMods_&b) && !(wanted&b)) { key(modifier(b),false); remoteMods_&=~b; }
}
std::uint8_t RemoteInput::pointerMods() {
    for(auto& a:actions_) if(a.kind==Kind::Modifier) a.used=true;
    const auto mask=std::uint8_t(state_.pending|state_.held|(state_.uppercase&&state_.mode==RemoteMode::Type?4:0));
    ensureMods(mask); state_.pending=0; return mask;
}
void RemoteInput::finishWindow(const char* name) {
    if(!state_.window) return;
    state_.window=false; if(active_) { key(name,true); key(name,false); }
}
void RemoteInput::release(Key code,bool cancelling) {
    auto& a=act(code);
    if(a.kind==Kind::Key) key(a.name,false);
    else if(a.kind==Kind::Button) button(a.arg,false);
    else if(a.kind==Kind::Click && !cancelling && !state_.drag && ready()) {
        const auto b=std::uint8_t(now_-a.down>=600?1:0); pointerMods(); button(b,true); button(b,false);
    } else if(a.kind==Kind::Modifier) {
        state_.held&=~a.arg;
        if(a.arg==4) {
            if(!cancelling && !a.used && now_-a.down<350) state_.uppercase=!state_.uppercase;
        } else if(!cancelling && !a.used && !a.cancel) state_.pending|=a.arg;
    }
    a={}; releaseMods();
}
bool RemoteInput::cancel(std::uint32_t now) {
    touch_.cancel();
    now_=now; finishWindow("esc");
    // Same physical order as the executing source, shared verified key map.
    for(unsigned row=0;row<4;++row) for(unsigned col=0;col<14;++col)
        release(cardputerKey({KeypadKind::Pressed,std::uint8_t(col),std::uint8_t(row)}).key,true);
    if(state_.drag) button(0,false);
    state_.drag=false; dragMods_=state_.pending=state_.held=0; releaseMods();
    moveX_=moveY_=0; panScheduled_=false; return !failed_;
}
void RemoteInput::sessionStarted() {
    touch_.cancel();
    state_.mode=RemoteMode::Type; // Source runSession resets mode for every connection.
    for(auto& a:actions_) a={};
    remoteMods_=dragMods_=state_.pending=state_.held=0;
    state_.drag=state_.window=false; moveX_=moveY_=0;
    lastMoveTick_=lastMoveSend_=lastPan_=0; option_.reset(); editorOption_=panScheduled_=false;
    active_=true; failed_=false; wasLocal_=port_.context().local;
}
void RemoteInput::sessionStopped() {
    touch_.cancel();
    active_=false;
    for(auto& a:actions_) a={};
    remoteMods_=dragMods_=state_.pending=state_.held=0;
    state_.drag=state_.window=false; moveX_=moveY_=0; option_.reset();
}
void RemoteInput::superKey(bool next,std::uint32_t now) {
    now_=now; if(!ready()) return;
    if(next) state_.pending|=8;
    else { key("cmd",true); key("cmd",false); }
}
void RemoteInput::press(Key code) {
    auto& a=act(code); a={}; a.down=a.repeat=now_;
    const auto c=port_.context();
    if(code==Key::Fn) { state_.fn=!state_.fn; return; }
    if(code==Key::Case) {
        if(c.local || !c.inSession) state_.uppercase=!state_.uppercase;
        else if(state_.mode==RemoteMode::Control) state_.precise=!state_.precise;
        else if(ready() && !(physical_&bit(Key::Option))) {
            a.kind=Kind::Modifier; a.arg=4; a.used=(physical_&~(bit(Key::Case)|bit(Key::Option)))!=0;
            state_.held|=4; ensureMods(4);
        }
        return;
    }
    if(!ready()) return;
    if(state_.window) {
        if(code==Key::Enter || code==Key::Grave) { finishWindow(code==Key::Enter?"enter":"esc"); return; }
        const auto d=direction(code);
        if(d>=0) { a.kind=Kind::Key; a.name=d==0?"up":d==1?"down":d==2?"left":"right"; key(a.name,true); }
        return;
    }
    const auto mod=std::uint8_t(code==Key::Control?1:code==Key::Alt?2:
        state_.mode==RemoteMode::Type && state_.fn && code==Key::Tab?8:0);
    if(state_.mode==RemoteMode::Control && !mod) {
        if(code==Key::Grave) { cancel(now_); return; }
        if(code==Key::F) {
            if(!c.dark && !state_.drag) {
                cancel(now_); key("alt",true);key("f7",true);key("f7",false);key("alt",false);state_.window=true;
            }
            return;
        }
        if(code==Key::Equal || code==Key::Minus) { zoom(code==Key::Equal?1:-1); return; }
        if(code==Key::Tab) {
            if(c.zoom) zoom(0);
            else { if(c.stretch) zoom(0); for(unsigned n=1;n<c.zoomCount;++n) zoom(1); }
            return;
        }
        const auto d=direction(code);
        if(d>=0) { a.kind=Kind::Move; a.arg=std::uint8_t(d); return; }
        if(code==Key::Enter) { if(!state_.drag) a.kind=Kind::Click; return; }
        if(code==Key::Space) {
            if(!state_.drag) { dragMods_=pointerMods(); state_.drag=true; button(0,true); }
            else { button(0,false);state_.drag=false;dragMods_=0;releaseMods(); } return;
        }
        if(code==Key::Backslash || code==Key::Quote) {
            a.kind=Kind::Button; a.arg=code==Key::Backslash?1:2; a.mods=pointerMods(); button(a.arg,true); return;
        }
        if(code==Key::LeftBracket || code==Key::RightBracket) {
            a.kind=Kind::Scroll; a.arg=code==Key::LeftBracket; wheel(a.arg?1:-1); return;
        }
        if(code==Key::E || code==Key::S || code==Key::A || code==Key::D) {
            a.kind=Kind::Pan; a.arg=code==Key::E?0:code==Key::S?1:code==Key::A?2:3; panScheduled_=false;
        }
        return;
    }
    if(mod) {
        a.kind=Kind::Modifier; a.arg=mod; a.cancel=(state_.pending&mod)!=0;
        state_.pending&=~mod; state_.held|=mod; return;
    }
    a.kind=Kind::Key; a.name=named(code,state_.fn);
    if(!a.name) { a.text[0]=keycapText(code,false); a.name=a.text; }
    a.mods=(state_.pending&~state_.held)|(state_.uppercase?4:0);
    for(auto& m:actions_) if(m.kind==Kind::Modifier) m.used=true;
    ensureMods(state_.pending|state_.held|(state_.uppercase?4:0)); state_.pending=0; key(a.name,true);
}
bool RemoteInput::touch(std::uint32_t frame,std::uint16_t x,std::uint16_t y,std::uint8_t b,std::uint32_t now) {
    const auto c=port_.context();
    if(!ready() || c.local || c.dark || state_.window || state_.drag || !(c.capabilities&DesktopTouch) ||
       !frame || x>=320 || y>=240 || b>1) return false;
    now_=now; pointerMods(); std::uint8_t p[9]; frameBytes(p,frame); word(p+4,x); word(p+6,y); p[8]=b;
    const bool sent=send('D',p,9); releaseMods(); return sent && !failed_;
}
void RemoteInput::contact(const FilteredTouch& point,std::uint32_t now) {
    const auto c=port_.context();
    if(!ready() || c.local || c.dark || state_.window || state_.drag || !(c.capabilities&DesktopTouch)) {
        touch_.cancel(); return;
    }
    if(point.pending) return;
    const auto click=touch_.sample(point.down,point.x,point.y,point.timed?point.observedAt:now,c.frame);
    if(click.valid) touch(click.frame,click.x,click.y,click.button,now);
}
void RemoteInput::timers() {
    const float dt=lastMoveTick_?float(now_-lastMoveTick_)/1000:0; lastMoveTick_=now_;
    if(!ready() || port_.context().local) return;
    float vx=0,vy=0; int px=0,py=0; std::uint32_t held=0;
    for(unsigned i=0;i<static_cast<unsigned>(Key::Count);++i) {
        if(!(physical_&(std::uint64_t{1}<<i))) continue;
        auto& a=actions_[i];
        if(a.kind==Kind::Key && std::strcmp(a.name,"shift") && std::strcmp(a.name,"ctrl") && std::strcmp(a.name,"alt") &&
           std::strcmp(a.name,"cmd") && now_-a.down>450 && now_-a.repeat>=40) { a.repeat=now_;key(a.name,true); }
        else if(a.kind==Kind::Scroll && now_-a.down>350 && now_-a.repeat>=70) { a.repeat=now_;wheel(a.arg?1:-1); }
        else if(a.kind==Kind::Pan) { if(a.arg==0)--py;else if(a.arg==1)++py;else if(a.arg==2)--px;else ++px; }
        else if(a.kind==Kind::Move) {
            if(a.arg==0)--vy;else if(a.arg==1)++vy;else if(a.arg==2)--vx;else ++vx;
            held=std::max(held,now_-a.down);
        }
    }
    if(px || py) {
        if(!panScheduled_ || now_-lastPan_>=200) { pan(px*32,py*32);lastPan_=now_;panScheduled_=true; }
    } else panScheduled_=false;
    if(vx || vy) {
        float speed=state_.precise?18.f:70.f+std::min(float(held)/800,1.f)*480;
        if(vx && vy) speed*=.7071f;
        moveX_+=vx*speed*dt*8; moveY_+=vy*speed*dt*8;
        if(now_-lastMoveSend_>=15) {
            const auto x=std::int16_t(std::clamp(moveX_,-32767.f,32767.f)),y=std::int16_t(std::clamp(moveY_,-32767.f,32767.f));
            std::uint8_t p[4]; word(p,x); word(p+2,y);
            if((x || y) && send('M',p,4,true)) { moveX_-=x;moveY_-=y;lastMoveSend_=now_; }
        }
    } else moveX_=moveY_=0;
}
void RemoteInput::update(KeyEvent event,std::uint32_t now) {
    now_=now;
    auto c=port_.context();
    if(c.local && !wasLocal_) cancel(now);
    wasLocal_=c.local;
    if(event.source==source_ && event.edge==KeyEdge::Reset) {
        cancel(now); physical_=0; option_.reset();editorOption_=false;
        port_.local({event,0,state_.fn,state_.uppercase,false,false}); return;
    }
    bool accepted=false,down=false;
    if(event.source==source_ && static_cast<unsigned>(event.key)<static_cast<unsigned>(Key::Count) &&
       (event.edge==KeyEdge::Down || event.edge==KeyEdge::Up)) {
        down=event.edge==KeyEdge::Down; const auto mask=bit(event.key);
        if(down!=bool(physical_&mask)) {
            accepted=true; if(down) physical_|=mask;else physical_&=~mask;
            if(act(Key::Case).kind==Kind::Modifier && down && event.key!=Key::Case) act(Key::Case).used=true;
            if(down && event.key==Key::Option) {
                cancel(now); if(c.editor) { editorOption_=true;option_.reset(); }
            }
            if(!down && event.key!=Key::Option) release(event.key);
        }
    }
    const bool optionDown=(physical_&bit(Key::Option))!=0;
    const auto gesture=editorOption_?ControlGesture::None:option_.update(optionDown,now,c.local);
    if(!optionDown) editorOption_=false;
    if(gesture!=ControlGesture::None) {
        cancel(now);
        if(gesture==ControlGesture::Cycle && c.inSession) state_.mode=state_.mode==RemoteMode::Type?RemoteMode::Control:RemoteMode::Type;
        port_.gesture(gesture);
    }
    if(accepted && down && (event.key==Key::Fn || event.key==Key::Case)) press(event.key);
    c=port_.context();
    const bool immediateOption=accepted && event.key==Key::Option && c.editor;
    const bool suppressed=optionDown || gesture!=ControlGesture::None;
    if(accepted && (immediateOption || (!suppressed && event.key!=Key::Option))) {
        if(c.local || !c.inSession) {
            if(down && event.key!=Key::Fn && event.key!=Key::Case) act(event.key)={};
            port_.local({event,down?keycapText(event.key,state_.uppercase):char(0),state_.fn,state_.uppercase,
                         bool(physical_&bit(Key::Control)),bool(physical_&bit(Key::Alt))});
        } else if(down && event.key!=Key::Fn && event.key!=Key::Case && !failed_) press(event.key);
    }
    timers();
}
} // namespace csos
