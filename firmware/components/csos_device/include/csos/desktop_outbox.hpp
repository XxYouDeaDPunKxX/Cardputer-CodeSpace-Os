#pragma once
#include "csos/desktop_uplink.hpp"
namespace csos {
struct DesktopOutboxToken { std::uint32_t session=0,generation=0; };
enum class DesktopOutboxResult : std::uint8_t { Queued,Busy,Invalid,Closed,Fault };
// One serial protocol worker opens/takes/closes. Other tasks enqueue copied
// commands using its immutable attempt token. No socket I/O or borrowed data.
bool openDesktopOutbox(DesktopRecordContext,DesktopOutboxToken&);
DesktopOutboxResult queueDesktopCommand(DesktopOutboxToken,std::uint8_t kind,
    const std::uint8_t*,std::size_t,std::uint32_t now);
bool takeDesktopBatch(DesktopOutboxToken,std::uint8_t*,std::size_t capacity,
    std::size_t& size);
bool clearDesktopMicrophone(DesktopOutboxToken);
// Opening worker only: stop new copies, retain the final essential drain.
bool sealDesktopOutbox(DesktopOutboxToken);
bool closeDesktopOutbox(DesktopOutboxToken);
} // namespace csos
