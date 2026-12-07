# Native remote movement publication

Native sessions use the [remote locomotion](remote-locomotion.md) predictor
also used by the retail observer. The transport decodes each packet once
into the native world model. The predictor uses the accepted world model and
message for actor creation, refresh, position and movement updates, and
removal. The local player's existing movement prediction supplies the
collision position and target velocity.

The native player and remote actors advance on the same SmartBox frame.
Queue 10 dispatch follows that frame's physics as described in the
[native admission rule](physics-shadow-observations.md#native-session-frames).
Successive movement stamps in one dispatch phase do not create an extra
physics step. A resolved actor can select a new turn and publish its cursor
at the signed starting bound with its prior XYZ. A pending link continues
to publish until the sequence gives the move manager its completion. An
accepted replacement movement command uses the frame boundary even if a
delayed update left part of the earlier interval unspent.

After dispatch, the native session samples remote placement, velocity,
motion lanes and the full current playback cursor together with the local
snapshot. The snapshot is published by the existing world-frame writer
and applies only to the matching object instance. A direct correction
parked by [lost-cell placement](lost-cell-placement.md) removes the
instance from the world frame and radar until it can be placed again.
The parked state is available before the collision world or Setup loads,
and survives a refresh of the same instance.
If the resident placement attempt fails, the instance stays out of the
frame until a subsequent accepted correction can place it. Deletion
clears the parked state with the instance. A snapshot for an old instance
cannot hide a replacement, and objects for which the predictor has no
placement result keep their wire placement. A session ends with no
resident predictions carried into the next login.
