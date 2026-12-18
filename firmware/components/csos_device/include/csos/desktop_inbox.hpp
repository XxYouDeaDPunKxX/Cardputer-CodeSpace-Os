#pragma once
#include "csos/desktop_receiver.hpp"
#include "sdkconfig.h"
#if CONFIG_CSOS_FRAME_TRACE
#include "csos/frame_trace.hpp"
#endif
namespace csos {
struct DesktopReceivedRecord {
    DesktopRecordHeader header{};
    DesktopImageRecord image{};
    DesktopImageLease lease{};
    std::array<std::uint8_t,421> small{};
#if CONFIG_CSOS_FRAME_TRACE
    TraceFrameRx trace{};
#endif
};
enum class DesktopInboxResult : std::uint8_t { Ok,Busy,Fault };
// One protocol producer and one presentation-task consumer per attempt. Buffers/queue
// outlive every lease. open/close require producer ownership; no I/O in getter.
bool openDesktopInbox(DesktopRecordContext);
DesktopReceivePort& nativeDesktopReceivePort();
// Producer-only: reserve a cumulative grant for the next serialized write.
// A failed write after preparation requires session close, never live retry.
bool prepareDesktopImageGrant(DesktopRecordContext,std::uint64_t&);
bool takeDesktopRecord(DesktopReceivedRecord&);
const std::uint8_t* desktopImageBytes(const DesktopImageLease&,std::size_t& size);
bool releaseDesktopImage(const DesktopImageLease&);
// Receiver must be cancelled/stopped first. Busy preserves queue/buffer lifetime
// while a consumer can still be reading/presenting. Try again after its release.
DesktopInboxResult closeDesktopInbox();
} // namespace csos
