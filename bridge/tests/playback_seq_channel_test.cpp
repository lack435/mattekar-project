#include "playback_seq.h"
#include "ac_animation_policy.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <new>

static size_t AllocationCount = 0;
void* operator new(size_t Size)
{
    ++AllocationCount;
    if (void* Memory = std::malloc(Size ? Size : 1)) return Memory;
    throw std::bad_alloc();
}
void operator delete(void* Memory) noexcept { std::free(Memory); }
void operator delete(void* Memory, size_t) noexcept { std::free(Memory); }

int main()
{
    // Same-pointer forward and reverse restarts, including a paused endpoint sample.
    if (!AcPlaybackRestartedInPlace(18.0f, 0.0f, 30.0f, 0, 20, false)) return 1;
    if (!AcPlaybackRestartedInPlace(2.0f, 20.0f, -30.0f, 0, 20, false)) return 2;
    if (!AcPlaybackRestartedInPlace(18.0f, 0.0f, 0.0f, 0, 20, false)) return 3;
    if (!AcPlaybackRestartedInPlace(2.0f, 20.0f, 0.0f, 0, 20, false)) return 4;

    // Cyclic wraps and ordinary motion/direction changes are not new episodes.
    if (AcPlaybackRestartedInPlace(18.0f, 0.0f, 30.0f, 0, 20, true)) return 5;
    if (AcPlaybackRestartedInPlace(10.0f, 11.0f, 30.0f, 0, 20, false)) return 6;
    if (AcPlaybackRestartedInPlace(10.0f, 9.0f, -30.0f, 0, 20, false)) return 7;
    if (AcPlaybackRestartedInPlace(10.0f, 9.0f, 30.0f, 0, 20, false)) return 8;
    if (AcPlaybackRestartedInPlace(10.0f, 11.0f, -30.0f, 0, 20, false)) return 9;
    if (!AcPlaybackShouldPrimeStartingHook(0.75f, 30.0f, 0, 20, false)) return 10;
    if (!AcPlaybackShouldPrimeStartingHook(20.75f, -30.0f, 0, 20, false)) return 11;
    if (AcPlaybackShouldPrimeStartingHook(0.75f, 30.0f, 0, 20, true)) return 12;
    if (AcPlaybackShouldPrimeStartingHook(3.0f, 30.0f, 0, 20, false)) return 13;
    if (!AcIsActivationCmd(0x000Bu)) return 14;
    if (!AcIsActivationCmd(0x000Cu)) return 15;
    if (AcIsActivationCmd(0x0003u)) return 16;

    // Snapshots away from the endpoint cannot prove an in-place restart.
    if (AcPlaybackRestartedInPlace(18, 2, 30, 0, 20, false)) return 17;
    if (AcPlaybackRestartedInPlace(2, 18, -30, 0, 20, false)) return 18;
    AcPlaybackRegistry Registry;
    if (Registry.Observe(1, 100, 18, 30, 0, 20, false) != 1) return 19;
    Registry.FinishFrame();
    if (Registry.Observe(1, 100, 0, 30, 0, 20, false) != 2) return 20;
    Registry.FinishFrame();
    if (Registry.Observe(1, 0, 0, 0, 0, 0, false) != 2) return 21;
    Registry.FinishFrame();
    if (Registry.Observe(1, 100, 10, 30, 0, 20, false) != 3) return 22;
    Registry.FinishFrame();
    if (Registry.Observe(1, 200, 10, 30, 0, 20, false) != 4) return 23;
    Registry.FinishFrame();
    Registry.FinishFrame(); // absent for a complete published frame
    if (Registry.Observe(1, 200, 10, 30, 0, 20, false) != 1) return 24;
    Registry.FinishFrame();

    constexpr uint32_t Objects = 1000;
    constexpr int Frames = 1000;
    for (uint32_t Id = 1; Id <= Objects; ++Id)
        Registry.Observe(Id, Id + 100, 10, 30, 0, 20, true);
    Registry.FinishFrame();
    const size_t Before = AllocationCount;
    const auto Started = std::chrono::steady_clock::now();
    for (int Frame = 0; Frame < Frames; ++Frame)
    {
        for (uint32_t Id = 1; Id <= Objects; ++Id)
            Registry.Observe(Id, Id + 100, float(Frame % 20), 30, 0, 20, true);
        Registry.FinishFrame();
    }
    const size_t Allocations = AllocationCount - Before;
    const double Milliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - Started).count();
    std::printf("playback registry: %u objects x %d frames, %zu allocations, %.3f ms total\n",
        Objects, Frames, Allocations, Milliseconds);
    if (Allocations != 0) return 25;
    return 0;
}
