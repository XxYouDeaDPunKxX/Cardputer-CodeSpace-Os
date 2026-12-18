#pragma once
#include <cstdint>
namespace csos {
// SDK-free observation seam. Native callers include sdkconfig first; PC replay
// explicitly selects the same developer option. No clocks or calls in Off.
#if CONFIG_CSOS_MEDIA_TELEMETRY
std::uint32_t mediaNow();
void mediaSlotWait(std::uint32_t);
void mediaQueueWait(std::uint32_t);
void mediaDraw(std::uint32_t);
void mediaFrame();
void mediaAudio(std::uint32_t bytes);
void mediaJpeg(std::uint32_t);
void mediaJpegBackend(bool block);
void mediaDmaWait(std::uint32_t);
void mediaWsDataCallback();
void mediaPlaybackReceive(unsigned samples,bool accepted);
void mediaPlaybackRender(unsigned before,unsigned after,bool played);
void mediaPlaybackWritten();
void mediaPlaybackDiscard(unsigned samples);
void mediaPixelCallback(std::uint32_t);
void mediaTransfer(std::uint32_t,bool completed);
void mediaFrameQuality(unsigned);
void mediaFrameIdentity(std::uint32_t session,std::uint32_t frame);
void mediaSettingsSave(std::uint32_t,unsigned result);
#else
inline std::uint32_t mediaNow(){return 0;}
inline void mediaSlotWait(std::uint32_t){}
inline void mediaQueueWait(std::uint32_t){}
inline void mediaDraw(std::uint32_t){}
inline void mediaFrame(){}
inline void mediaAudio(std::uint32_t){}
inline void mediaJpeg(std::uint32_t){}
inline void mediaJpegBackend(bool){}
inline void mediaDmaWait(std::uint32_t){}
inline void mediaWsDataCallback(){}
inline void mediaPlaybackReceive(unsigned,bool){}
inline void mediaPlaybackRender(unsigned,unsigned,bool){}
inline void mediaPlaybackWritten(){}
inline void mediaPlaybackDiscard(unsigned){}
inline void mediaPixelCallback(std::uint32_t){}
inline void mediaTransfer(std::uint32_t,bool){}
inline void mediaFrameQuality(unsigned){}
inline void mediaFrameIdentity(std::uint32_t,std::uint32_t){}
inline void mediaSettingsSave(std::uint32_t,unsigned){}
#endif
} // namespace csos
