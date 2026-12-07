# D3DService world marker placement

The live Decal HUD audit found a VTank route-marker regression. Both stock and
the native sidecar published a purple Ring at the active checkpoint and a
magenta Cube along the route. Stock drew the ring and segment near the player.
Native delivered both records across the view switch, but its marker actors
were about 50 km from the player. The emulated Original View scene also lacked
an admission path for shape triangles.

## Coordinate fields

`AnchorToCoords` and `OrientToCoords` supply `(north/south, east/west, altitude)`.
The first two fields are signed map coordinates in Decal's order. Altitude is
in metres. Convert into AC world metres before the usual AC-to-UE handedness
conversion and subtraction of the current UE world origin:

```
world_east_m  = (east_west   + 101.95) * 240
world_north_m = (north_south + 101.95) * 240
world_up_m    = altitude
```

This is the inverse of `AcMapCoordinates::FromLandblockLocal`. For the stock
route's recorded north/east pair `(33.302725, 56.645021)`, the result is
approximately `(38062.805, 32460.654)` metres. This is landblock `0xC6A9`
at local `(46.805, 12.654)`. Use the same conversion for a coordinate anchor
and a coordinate orientation target. An object anchor's relative offset is
already east/north/up in metres and is applied once, without the map origin.
An invalid coordinate anchor hides its marker. An invalid orientation target
leaves a valid marker at its default orientation.

## Shape presentation

Both native views consume the same world transform, shape, color and visibility
state. Original View draws the shape triangles in its world frame, where
terrain and other scene geometry can occlude them, before the UI composition.
This includes coordinate and object anchors, the convenience pointer and the
existing primitive shapes. Text continues through the existing text pass.
The geometry source for Original View is available at runtime independent of
CPU access to cooked engine static mesh render buffers.

The native sidecar already accepts uniform and independent X/Y/Z scale
values. Propagate all three axes to UE for world shapes. A route segment uses
one oriented cube. The live route placed it at the midpoint, gave it a
Y scale of 9.858 for the 9.858 m segment, and pointed it at the next
checkpoint. Its local Y axis follows that direction. A coordinate-anchored
shape uses one metre per mesh unit before per-axis scaling. The existing
object-marker and convenience-pointer size calibration stays in effect for
those markers.

Retain the original X field and add independent Y/Z fields to the versioned,
local native marker section. The stock bridge channel keeps its uniform scale
fallback and its existing ABI. Preserve the native section's writer-generation,
seqlock and process-lifetime semantics.

## Live control

Use the same generated outdoor character and saved two-waypoint route in
stock and native. At the Arwic gate, compare the active ring and the oriented
segment in foliage-free space, through both native G switches while VTank
continues navigation. Use the sidecar's marker publications and the posed UE
marker transforms to distinguish missing geometry from bad placement.
