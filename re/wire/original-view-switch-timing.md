# Original View switch timing

The Development-only `ac.OriginalView.SwitchTiming 1` observer measures a
gameplay G/F7 action from its accepted input timestamp to game-window
backbuffer submission. Enable it while settled in the source view, before
the first measured press. Wait for each `AC_VIEW_SWITCH` record before
starting the next switch. Disable the observer with value 0.

This reimplements the temporary observer used for the packaged Intel
measurements in issue 6113. It uses Slate's backbuffer-ready callback, which
precedes Present. It measures neither display scanout nor the time for an
automation client to issue the key. The game thread queues its view and
readiness sample after the view update, behind any render-target commands
for that update and before the next Slate window draw. The render thread
records only the target viewport window. Screenshots and backbuffer readback
are outside the timing interval.

For emulated Original View, first image means the Original View target is
shown. Complete means a newly prepared scene has no pending terrain cells,
static placements or entity draws. Missing assets are counted separately.
The first and complete samples can refer to the same submission. The retail
frame source arrives as a composed frame and uses that frame for both.
Return to Remastered measures the first restored backbuffer at the held
pose. There is no additional Remastered content check.

The present-gap count includes the interval spanning the accepted key and
ends on the complete submission. Gaps longer than 50 ms are counted.
The game tick closes an incomplete request after 15 seconds even if the
window stops submitting backbuffers. A backbuffer that arrives at or after
the deadline cannot complete the request. Disabling or detaching the observer,
canceling an entry, or accepting a new switch closes the pending request as
canceled. These outcomes retain any first image already observed and are
excluded from completed results.

`ac.LegacyView.Control enter|exit` passes the console command's own time as
the press time, so an automation client that cannot press G can time a switch
the same way. Uncap the frame rate (`t.MaxFPS 0`) to read a switch's frame
count rather than the cap.

The live automation test `Mattekar.Live.OriginalView.SwitchSoak` stresses the
switch rather than timing it. With the local server up and a rendering editor,
it starts its own play session and logs in natively. It then makes 50 switches
while the player walks and toggles through two teleport holds. It checks that
the walk continues, the camera pitch holds for the first frames, and the input
bindings and inventory window follow the view. Run it with
`Automation RunTests Mattekar.Live.OriginalView.SwitchSoak`. A headless editor
skips it.

Use a fixed camera and matching resolution and frame pacing. Take the cold
sample from a fresh process at each pose, then repeat both directions without
changing the pose. Record the build configuration, adapter and source. The
retail frame source in a retail-backed development session provides the
stock-rendered toggle control. Standalone stock does not implement a toggle
between the two Mattekar views.
