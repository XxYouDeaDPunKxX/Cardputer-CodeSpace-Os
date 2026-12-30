#pragma once
#include <cstdint>
namespace csos {
class ControlGesture {
public:
    enum Action { None, Cycle, Open, Close };
    // Port of the existing product's ControlGesture.h at0592cf7fe300d33fa01c341b09e780edc3ed70bb.
    void reset() { held_=fired_=localAtPress_=false; since_=0; }
    Action update(bool down,std::uint32_t now,bool local) {
        if (down && !held_) { held_=true; fired_=false; localAtPress_=local; since_=now; }
        if (down && held_ && !fired_ && std::uint32_t(now-since_)>=1000) { fired_=true; return Open; }
        if (!down && held_) { held_=false; if (!fired_) return localAtPress_ ? Close : Cycle; }
        return None;
    }
private:
    bool held_=false, fired_=false, localAtPress_=false;
    std::uint32_t since_=0;
};
} // namespace csos
