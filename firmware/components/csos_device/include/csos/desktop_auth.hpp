#pragma once
#include "csos/desktop_protocol.hpp"
namespace csos {
bool buildDesktopReply(const DesktopChallenge&,DesktopRole,std::uint32_t requestedCaps,
    std::uint32_t attempt,const char* pin,DesktopReply&);
} // namespace csos
