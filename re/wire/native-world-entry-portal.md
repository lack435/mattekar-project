# Portal space on character entry

On the installed stock client, selecting Enter World at the character list enters
portal space before the destination appears. The injected reader observed
`client_in_portal_space` rise and fall during a standalone stock session on
dantop. The teleport sequence stayed at zero during entry.

The native client sends the existing initial `LoginComplete` (`0x00A1`) before it
publishes the first world frame. The first frame of each native world-entry epoch
starts a presentation hold. The same action works when the account returns to the
roster and enters again.

The entry hold takes its destination from the published player cell and requests
the same portal streaming window used for travel. The teleport gate waits for
the destination terrain, scenery and mirrored objects. In
Original View it also waits for the emulated destination frame. Once the gate is
ready, the same tunnel collapse and world reveal used by an in-world teleport play.
The visual hold leaves the timing and count of initial login acknowledgements
unchanged. An actual native teleport uses its own destination and ready
acknowledgement.

## Switching views while in portal space

The native portal cover leaves the view-toggle input route available. Original
View selects the Classic DAT tunnel. Remastered selects the configured portal
Effects rendition. If that selection changes while a tunnel is mounted, the
portal gate replaces its capture and composite during the same hold. The new
tunnel continues the current visual phase with the existing clocks. If its
mesh is still loading, a black cover hides the old rendition until the
replacement is ready or the transition releases. The resolver prewarms the
Classic tunnel even while Remastered is selected, so a normal switch can use
the DAT mesh immediately. The view switch leaves the hold number, destination
readiness and acknowledgement ownership with the active transition.
