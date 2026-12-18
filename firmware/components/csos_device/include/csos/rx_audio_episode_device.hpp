#pragma once
#include "sdkconfig.h"
#include "csos/rx_audio_episode.hpp"
namespace csos {
// Account/Audio: existing RX worker only. Service: existing audio worker only.
// Reset before new producers start, after both prior owners have stopped.
#if CONFIG_CSOS_RX_EPISODES
std::uint32_t rxEpisodeNow();
void rxEpisodeReset();
void rxEpisodeAccount(RxEpisodeTotals);
void rxEpisodeAudio();
void rxEpisodeService();
#else
inline std::uint32_t rxEpisodeNow(){return 0;}
inline void rxEpisodeReset(){}
inline void rxEpisodeAccount(RxEpisodeTotals){}
inline void rxEpisodeAudio(){}
inline void rxEpisodeService(){}
#endif
} // namespace csos
