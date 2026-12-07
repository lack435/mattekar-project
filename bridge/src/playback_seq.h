#pragma once

#include <stdint.h>
#include <unordered_map>

// Pure restart classifier for the v39 playback generation. The client can reuse an
// AnimSequenceNode allocation, so pointer identity alone cannot identify an episode.
// A non-cyclic endpoint reset is evidence of a restart. Snapshots can miss resets
// (including same-allocation reuse); this is an observed generation, not an event count.
inline bool AcPlaybackRestartedInPlace(float PrevFrame, float Frame, float FrameRate,
                                       int32_t LowFrame, int32_t HighFrame, bool Cyclic)
{
    if (Cyclic) return false;
    const float ResetEpsilon = 0.25f;
    const float EndpointWindow = 1.25f; // tolerate one render sample after the reset
    const bool ResetForward = FrameRate >= 0.0f
        && Frame <= static_cast<float>(LowFrame) + EndpointWindow
        && Frame + ResetEpsilon < PrevFrame;
    const bool ResetReverse = FrameRate <= 0.0f
        && Frame >= static_cast<float>(HighFrame) - EndpointWindow
        && Frame > PrevFrame + ResetEpsilon;
    return ResetForward || ResetReverse;
}

// Persistent render-thread bookkeeping. Observe each published object, then finish
// the frame to discard absent objects. Stable populations allocate nothing per frame.
class AcPlaybackRegistry
{
public:
    uint32_t Observe(uint32_t ObjectId, uint32_t Node, float Frame, float FrameRate,
                     int32_t LowFrame, int32_t HighFrame, bool Cyclic)
    {
        auto& Entry = Entries[ObjectId];
        const bool Restarted = Node != 0 && Node == Entry.Node &&
            AcPlaybackRestartedInPlace(Entry.Frame, Frame, FrameRate, LowFrame, HighFrame, Cyclic);
        if (Node != 0 && (Node != Entry.Node || Restarted)) ++Entry.Generation;
        Entry.Node = Node;
        Entry.Frame = Frame;
        Entry.Seen = true;
        return Entry.Generation;
    }

    void FinishFrame()
    {
        for (auto It = Entries.begin(); It != Entries.end();)
        {
            if (!It->second.Seen) It = Entries.erase(It);
            else
            {
                It->second.Seen = false;
                ++It;
            }
        }
    }

private:
    struct FEntry
    {
        uint32_t Generation = 0;
        uint32_t Node = 0;
        float Frame = 0.0f;
        bool Seen = false;
    };
    std::unordered_map<uint32_t, FEntry> Entries;
};
