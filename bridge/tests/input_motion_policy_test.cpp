#include <cassert>
#include <string>
#include <vector>

#include "input_motion_policy.h"

// The calls one frame makes, in order: "+0"/"-0" start/stop motion 0, "run"/"walk" the run mode.
static std::vector<std::string> Frame(bool (&Active)[2], const bool (&Desired)[2], bool bRun)
{
    std::vector<std::string> Calls;
    AcInputApplyMotionFrame(Active, Desired, bRun,
        [&Calls](int Index, bool bOn) { Calls.push_back((bOn ? "+" : "-") + std::to_string(Index)); },
        [&Calls](bool bOn) { Calls.push_back(bOn ? "run" : "walk"); });
    return Calls;
}

int main()
{
    using Calls = std::vector<std::string>;

    // #3948: forward held at a walk, then released in the frame the run mode returns. The stop must
    // land before the run mode changes, or set_hold_run re-applies the walk as a run first.
    bool Active[2] = {true, false};
    assert((Frame(Active, {false, false}, true) == Calls{"-0", "run"}));
    assert(!Active[0]);

    // A press in the frame the run mode changes starts in the new mode.
    assert((Frame(Active, {true, false}, false) == Calls{"walk", "+0"}));
    assert(Active[0]);

    // Releases come before presses, so one motion lets go before its opposite starts.
    assert((Frame(Active, {false, true}, false) == Calls{"-0", "walk", "+1"}));
    assert(!Active[0] && Active[1]);

    // A held motion is not re-sent; the run mode is applied every frame (the client no-ops it).
    assert((Frame(Active, {false, true}, true) == Calls{"run"}));
    return 0;
}
