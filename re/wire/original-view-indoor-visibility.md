# Original View indoor visibility

Retail 2015 renderer behavior for indoor cells. Addresses are retail virtual addresses.

## Viewer cell

`SmartBox::update_viewer` (0x453D80) adjusts the camera pivot when the player is
indoors, then runs a sphere transition from that pivot to the sought camera pose.
On success it passes the transition's realized position to `set_viewer` and
keeps the transition's current cell as the viewer cell. If the transition fails,
it tries to resolve the sought position directly. If that also fails,
`set_viewer` copies the player's position and rotation to both the realized and
sought poses and the viewer cell is cleared. The next camera update blends
from the reset pose using the existing update clock. The player and camera can
be in different cells after a portal crossing.

`SmartBox::RenderNormalMode` (0x453B40) updates the projection from the realized
viewer pose. With an indoor viewer, it submits that viewer cell to the indoor
draw path. The cell the player last crossed does not select the render root.

## Portal traversal

`PView::DrawInside` (0x5A6970) installs the viewer cell's visible-cell (stab)
list, seeds a full-window view for the viewer cell, and assembles the draw list
through `PView::ConstructView` (0x5A68C0). A cell in the stab list is eligible
for traversal. It still needs a view through a portal. The incoming reciprocal
portal is excluded on that visit.

`PView::ClipPortals` (0x5A6630) clips each eligible opening against the incoming
view. It forwards the surviving aperture to the destination cell.
`CCellPortal::UnPack` (0x53C810) stores the exact-match flag from bit 0 and the
opening side from bit 1. A portal whose exact-match flag is clear and whose
reciprocal index is valid is clipped again against the destination opening
(`PView::OtherPortalClip`, 0x5A6510). Each side uses its own cell transform.
A surviving view limits the geometry drawn through the opening.

## Academy doorway control

In landblock 0x8602, room 0x860201B0 portal 0 (polygon 12) reaches 0x860201B3
portal 0 (polygon 9). Both flags are 0x0002, so the two openings must be clipped.
The openings sit at local Y -25 m and their vertices have opposite winding.
Their high-X bottom vertices differ by about 3 mm. The connector's other portal
(polygon 8) leads to 0x860201B1. Both 0x860201B3 and 0x860201B1 are in the viewer
room's stab list.

The two reported camera positions differ by about 2.16 cm and are both
geometrically inside 0x860201B0. They point through the first opening from about
5.25 m away. Compare the runtime viewer cell, the cells admitted by the portal
walk, and the room geometry submitted for that view when reproducing the
doorway. The number of loaded cells alone does not describe portal visibility.

At 2124 x 1294 the Original View failure kept 0x860201B0 as the viewer and
submitted room geometry for both 0x860201B0 and 0x860201B3. The portal walk
omitted 0x860201B1 and all rooms beyond it. At the nearby working pose it
admitted and submitted all three. Both stock control poses preserved the
view through the arch.

Projected and intersected apertures must drop coincident consecutive vertices,
including a duplicate at the closing edge. Clipping nearly matching reciprocal
openings can produce a pair of points that differ only by a rounding step.
The edge between them does not describe a different portal boundary. Passing
it as a clipping plane to the next portal can discard the downstream view.
