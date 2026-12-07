# Original View outdoor terrain extent

## Retail draw distance

The retail client stores landscape draw distance in the Windows Documents
known folder, under `Asheron's Call/UserPreferences.ini`. The key is
`LandscapeDrawDistance` in `[Render]`. The saved value is a named choice.
The renderer registers `VeryLow` (3), `Low` (5), `Medium` (8), `High` (11),
`VeryHigh` (15), and `Extreme` (25). The Shoushi comparison profile stores
`VeryLow`. The default before reading preferences is `Medium`.
This preference is local to the client. The character option flags in
`PlayerDescription` do not carry it.

`Render::Startup` (0x54F5C0) registers this value at 0x0081FFB4.
`Render::UpdateFromPreferences` (0x54E460) passes the selected radius to
`SmartBox::set_mid_radius` (0x4531C0). `LScape::SetMidRadius` (0x505660)
uses a square array with side width `2 * radius + 1`. Its midpoint follows
the loaded player landblock. The viewer determines which loaded blocks
are visible. `LScape::draw` (0x506D90) walks the view's block list in
reverse and submits only blocks that pass the active view intervals and
the height-range test.

Distance from the loaded midpoint controls the grid size independently
of the coverage limit. The [grid table](original-view-coarse-terrain.md#grid-selection)
applies at every preference. In the radius-three Shoushi topology the
last ring draws a 2x2 grid. At radius five and higher, rings from five
outward draw a 1x1 grid.

## Original View inputs

The retail-backed scene uses the validated live player preference. The
hidden retail client's temporary topology radius can differ from that
preference. A scene without a live retail preference reads the saved
choice from Documents, with radius 8 as the default for a missing or
unrecognized value. Resolve the known folder through Windows so redirected
Documents paths work. Reading the setting leaves the file unchanged.

The ACOV v4 developer cache puts a 32-bit centre landblock word and a
32-bit bake radius after the v3 header. The extent intersects the
selected player-centred square. It includes keys for all coarse grid
strides across that extent and full-size blends near the bake centre.
Bake at the player landblock used by the comparison and include the
selected radius. Older local caches retain the original two-block
preview around the camera. Geometry heights come from the authored world
terrain table. Original View's extent does not require enlarging the
Remastered terrain streaming window.

At radius 25 the square contains at most 2,601 blocks and 3,576 terrain
quads before viewport culling. The preview samples only the reduced grid
for the 2x2 and 1x1 rings. It rejects outer blocks outside the camera
frustum using the height range from those sampled positions before
creating their textured draws.
