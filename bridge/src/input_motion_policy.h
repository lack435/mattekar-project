#pragma once

// One input frame's held motions and run mode, in the order the client needs them.
//
// The client's set_hold_run re-applies whatever motion is still held in the new mode. So the run
// mode changes only between the releases and the presses: a motion released this frame stops in
// the mode it was held in, and one pressed this frame starts in the new mode. Changing the run mode
// first turned a walk released together with the return to run into a run that the stop then
// trailed, and the character covered metres after letting go (#3948).
template <int MotionCount, typename SetMotionType, typename SetRunType>
void AcInputApplyMotionFrame(bool (&Active)[MotionCount], const bool (&Desired)[MotionCount], bool bRun,
    SetMotionType&& SetMotion, SetRunType&& SetRun)
{
    // Releases before presses, too, so e.g. StrafeLeft lets go before StrafeRight starts.
    for (int Index = 0; Index < MotionCount; ++Index) {
        if (Active[Index] && !Desired[Index]) {
            SetMotion(Index, false);
            Active[Index] = false;
        }
    }
    SetRun(bRun);
    for (int Index = 0; Index < MotionCount; ++Index) {
        if (!Active[Index] && Desired[Index]) {
            SetMotion(Index, true);
            Active[Index] = true;
        }
    }
}
