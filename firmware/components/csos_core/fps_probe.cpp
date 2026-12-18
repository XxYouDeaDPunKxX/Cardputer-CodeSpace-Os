#include "csos/fps_probe.hpp"
#include <cstdio>
namespace csos {
bool FpsProbe::report(FpsEvent event,std::uint32_t now,FpsWrite write) {
    if(!write || event>FpsEvent::Exit || (event==FpsEvent::Sample && now-lastAt_<1000u))return false;
    const char* name=event==FpsEvent::Sample?"sample":event==FpsEvent::Select?"select":"exit";
    char line[224];
    const auto size=std::snprintf(line,sizeof line,
        "[CSOS] fps_probe event=%s ms=%lu seq=%lu cap=%u selected_ms=%lu dt_ms=%lu frames=%lu total=%lu\n",
        name,static_cast<unsigned long>(now),static_cast<unsigned long>(sequence_),unsigned(cap_),
        static_cast<unsigned long>(selectedAt_),static_cast<unsigned long>(now-lastAt_),
        static_cast<unsigned long>(total_-lastTotal_),static_cast<unsigned long>(total_));
    if(size<=0 || std::size_t(size)>=sizeof line || !write(line,std::size_t(size)))return false;
    lastAt_=now;lastTotal_=total_;return true;
}
} // namespace csos
