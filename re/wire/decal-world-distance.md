# Decal world-filter distances

Observed through the installed Decal Adapter on rendered stock, using the
source-only observer on generated +Zevolani in Arwic. Mag-Tools had a live
PluginCore instance and appraised the generated character's corpse. Its
exception log did not grow when the corpse left scope.

`IWorld.Distance2D(first, second)` returns horizontal Euclidean distance in
map units, with 240 metres per unit. `Distance3D` includes the height difference
in the same units. Translate X and Y by 192 metres per landblock step: the
cell's high byte indexes east, and the next byte indexes north. Low cell bits
do not contribute to the translation. Both methods are symmetric and return
zero for self or when either id is absent from the world filter.

A stock door at local `(113.64099884, 84.70140076, 37.28199768)` and player at
`(46.80500031, 4.21899986, 42.01000214)` in the same landblock gave 2D distance
`0.43589920538453497` and 3D distance `0.43634413939724781`. A chest in the
adjacent southern landblock confirmed the 192-metre translation.
Known inventory objects with zero cell and origin were measured from those
zero coordinates, rather than redirected to their container or rejected.
For example, an unplaced taper gave `208.413469692023` horizontally from the
same player position. Do not substitute the physics pointer's metre distance
or invent zero merely because an object lacks a positioned physics actor.

The releasing object remains in `IWorld.Item` during `ReleaseObject`, so both
distance methods can still read its last position. Stock reported
`0.36634616119926428` horizontally for the generated corpse in that callback.
Before `ReleaseDone`, it is removed: lookup is null and both distances are zero.
The host must preserve this order. A retained COM reference to the released
object can outlive the lookup entry, but does not keep it in the world filter.

The native COM methods return `E_POINTER` for an absent distance output, and
otherwise return `S_OK` with the computed value, including zero for a missing id.
