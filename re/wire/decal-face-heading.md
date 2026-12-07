# Decal FaceHeading

The installed x86 type library declares `IACHooks.FaceHeading(float degrees,
VARIANT_BOOL flag, VARIANT_BOOL* result)`. In the first generated stock test,
each finite call returned `S_OK` and a raw result of `-1`. A request for
-90 degrees reached about +90 degrees of raw quaternion yaw, consistent with
compass headings increasing clockwise from north. Historical public client
documentation describes the same compass direction.
[SkunkWorks API](https://skunkworks.sourceforge.net/Skapi.html)

In an isolated stock run, the player started at the same north-facing pose for
each phase. Idle produced no turn or movement reports. A request for 90 degrees
with either flag returned `S_OK` / `-1` and settled at -90 degrees raw yaw.
Both turns published `F753` position updates about a second apart. The observer
saw no `F61C` start or stop for either turn. The first changed `F753` followed
the false call by 26 ms and the true call by 5.25 s. This single pair establishes
the common turn and reporting path. The matched run below shows the 5.25 s was not
a flag difference.

A matched stock run of eight idle 90 degree turns (#6901) separated the flags
by turn rate, not onset. Both flags started within the same 8-34 ms. True
settled in 687-727 ms and false in 1070-1091 ms, a ratio of about 1.5: the
run multiplier the client applies to a turn under the Run hold key. Both ended
exactly on the heading. The second position report, about a second in, read
90 degrees for every true call and 85.9 for every false one, which was still
turning. So the flag picks the turn's hold key: true turns at the run rate and
false at the walk rate, whatever the character's own run state.

The native action accepts the finite compass heading, wraps it into one
revolution, and turns on the transport-owned local movement lane with the
flag's hold key (Run for true, none for false). An accepted turn returns `S_OK` with
`VARIANT_TRUE`. A turn the movement owner declines returns `S_OK` with
`VARIANT_FALSE`. The turn uses the normal position reports without creating a
keyboard turn start or stop report.
It carries the heading as f32 bits in the first argument and the boolean as
0 or 1 in the second. The remaining arguments are zero.
