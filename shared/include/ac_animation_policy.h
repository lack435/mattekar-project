#pragma once

#include <math.h>
#include <stdint.h>

// Activation commands are held two-state motions. Keep this single runtime definition in
// sync with datpipe Exporter.Skeletal.ActivationCmdLowBits; the portable parity test parses it.
inline bool AcIsActivationCmd(uint32_t Command)
{
    return Command == 0x000Bu || Command == 0x000Cu;
}

// A newly observed authoritative node should replay its starting-edge hook only when the
// clip was already resident and the client is still displaying that starting frame. If the
// asset loaded asynchronously, the client has already executed every hook through the sampled
// cursor and UE must prime there without replaying history.
inline bool AcPlaybackShouldPrimeStartingHook(float Frame, float FrameRate,
                                              int32_t LowFrame, int32_t HighFrame,
                                              bool LoadedAfterPending)
{
    if (LoadedAfterPending) return false;
    const int32_t DisplayFrame = static_cast<int32_t>(floorf(Frame));
    return DisplayFrame == (FrameRate < 0.0f ? HighFrame : LowFrame);
}
