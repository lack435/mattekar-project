# Retail Vivid Targeting Indicator

Retail paints the selected-object indicator in the SmartBox UI layer:
after the world and below the rest of the HUD. World depth does not hide
it. It is visible only when the Vivid Targeting Indicator player option is
enabled and the selection is an eligible world object. The player itself,
items it owns, and items inside containers have no indicator. Stock updates
the tint from the same radar-color lookup used for the target's blip.
Selection eligibility and click handling are separate from this display.

The installed language DAT's SmartBox layout, 0x2100000F, has a selected
group 0x10000038 with four children 0x10000039 through 0x1000003C (NW, NE,
SW, SE), each 12 by 12 pixels. Offscreen element 0x10000045 is 24 by 24.
The client assigns the images at runtime. Portal DAT enum category
0x10000009 points to mapper 0x2500000D. The first four nonzero entries
map the selected corners to 0x06004C40 through 0x06004C43. The following
eight map NW, N, NE, W, E, SW, S, SE to 0x06004C44 through 0x06004C4B.
The twelve installed records are A8R8G8B8 with grayscale lighting and
separate alpha coverage. The renderer creates a tinted image from this art
and the selected object's color. In the 1024 x 768 Academy witness, all
423 opaque pixels across the four corners and west arrow matched the
installed red and green bytes and the blue byte multiplied by 0.5 and
truncated. The selected NPC's radar color was (1, 1, 0.5). Apply the RGB
multipliers directly to the encoded DAT bytes before upload, preserving
the sprite's alpha coverage. A linear-light multiplication by a Slate
vertex tint changed the measured blue ratio as the texel value varied.
The assets are read from the player's installed DATs.

The selection sphere supplies the screen rectangle and the offscreen
direction. The retail corner placement and screen-edge margin are
documented in [the selection-indicator observations](../offsets/selection-indicator.md).
Onscreen retail uses the four fixed art orientations at integer screen
coordinates from its target RECT. Offscreen the angle is measured
clockwise from screen up. The
arrow image changes at 23, 68, 113, 158, 203, 248, 293, and 338 degrees.
Edge choice uses separate boundaries at 45, 135, 225, and 315 degrees.
Retail projects onto that edge with half the orthogonal screen dimension
times the tangent, centers the arrow along the edge, and clamps its
top-left to an eight-pixel inset. It converts the result to integer
screen pixels. The stock sample should check exact tint, transition
between the rect and arrow, and clipping at non-square viewports.

Evidence anchors in the 2015 client are the VividTargetIndicator
initialization (0x4F78A0), constructor (image-enum requests at 0x4F7838),
tint application (0x4F6A70), draw callback (0x4F6EF0), and the target
selection sphere query in SmartBox (0x452E60).

In the emulated Original View the indicator uses the camera and viewport
actually used for that frame. The development raw stock-frame transport
already contains the visible stock marker whenever it captures the stock
UI. Mattekar's Remastered marker has separate viewport ownership so the
Original View purity check can detect it if it is visible in Original View.
