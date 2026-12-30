#pragma once
#include "csos/control_gesture.hpp"
#include "csos/desktop_uplink.hpp"
#include "csos/local_keys.hpp"
#include "csos/touch_input.hpp"
namespace csos {
enum class RemoteMode : std::uint8_t { Type,Control };
struct RemoteInputContext {
    bool inSession=false,local=true,editor=false,ready=false,dark=false;
    std::uint32_t frame=0,capabilities=0;
    std::uint8_t zoom=0,zoomCount=1;
    bool stretch=false;
};
struct RemoteInputSnapshot {
    RemoteMode mode=RemoteMode::Type;
    bool fn=false,uppercase=false,precise=false,window=false,drag=false;
    std::uint8_t pending=0,held=0;
};
class RemoteInputPort {
public:
    virtual ~RemoteInputPort()=default;
    virtual RemoteInputContext context() const=0;
    virtual DesktopUplinkResult enqueue(std::uint8_t,const std::uint8_t*,std::size_t,std::uint32_t)=0;
    virtual void local(const LocalKey&)=0;
    virtual void gesture(ControlGesture::Action)=0;
};
// Physical ADV keys and filtered touch. Application-task owner, no I/O/heap/renderer.
// Native port must bind copied commands to the immutable current outbox token.
class RemoteInput {
public:
    explicit RemoteInput(RemoteInputPort& port,std::uint8_t source=0):port_(port),source_(source) {}
    void update(KeyEvent,std::uint32_t now);
    void sessionStarted();
    void sessionStopped();
    bool cancel(std::uint32_t now);
    void superKey(bool next,std::uint32_t now);
    void contact(const FilteredTouch&,std::uint32_t now);
    bool touch(std::uint32_t frame,std::uint16_t x,std::uint16_t y,std::uint8_t button,std::uint32_t now);
    RemoteInputSnapshot snapshot() const {
        auto view=state_;
        if(view.drag) view.held|=dragMods_; // Existing HUD shows the modifier held by a drag.
        return view;
    }
    bool failed() const { return failed_; }
    unsigned physicalPressed() const {
        auto bits=physical_;unsigned count=0;
        for(;bits;bits&=bits-1)++count;
        return count;
    }
private:
    enum class Kind : std::uint8_t { None,Key,Move,Button,Scroll,Modifier,Pan,Click };
    struct Act {
        Kind kind=Kind::None;
        std::uint8_t arg=0,mods=0;
        const char* name=nullptr;
        std::uint32_t down=0,repeat=0;
        char text[2]{};
        bool used=false,cancel=false;
    };
    Act& act(Key key) { return actions_[static_cast<unsigned>(key)]; }
    bool ready() const;
    bool send(std::uint8_t,const std::uint8_t*,std::size_t,bool motion=false);
    void key(const char*,bool);
    void button(std::uint8_t,bool);
    void wheel(int);
    void zoom(int);
    void pan(int,int);
    void ensureMods(std::uint8_t);
    void releaseMods();
    std::uint8_t pointerMods();
    void press(Key);
    void release(Key,bool cancelling=false);
    void timers();
    void finishWindow(const char*);
    RemoteInputPort& port_;
    std::uint8_t source_,remoteMods_=0,dragMods_=0;
    RemoteInputSnapshot state_{};
    Act actions_[static_cast<unsigned>(Key::Count)]{};
    ControlGesture option_;
    TouchGesture touch_;
    std::uint64_t physical_=0;
    std::uint32_t now_=0,lastMoveTick_=0,lastMoveSend_=0,lastPan_=0;
    float moveX_=0,moveY_=0;
    bool active_=false,failed_=false,editorOption_=false,wasLocal_=true,panScheduled_=false;
};
} // namespace csos
