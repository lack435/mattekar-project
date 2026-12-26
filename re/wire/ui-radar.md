# UI radar

How the 2015 client draws and drives its radar (`gmRadarUI`; layout `0x21000074`, `classic_floatyradar`,
root `0x100006D3`, 120 x 140): the heading-up blips, their colours and shapes, the compass tokens, the
coordinates line and the two buttons. Element trees are in [ui-panels.md](ui-panels.md). The core
implements this note in `FUiPanel::SetRadarView` and `FindRadarContactAt` (`AcUiPanelRadar.cpp`).

## Elements and properties

| Element | What |
|---|---|
| `0x1000003F` | the disc, image `0x06004CC1`, 120 x 120 at (0, 0) |
| `0x10000040` .. `0x10000043` | the north, east, south and west tokens, 10 x 9 |
| `0x1000003E` | the coordinates line: text, 120 x 18 at (0, 120), font `0x40000001`, centred, image `0x06004CC0` |
| `0x10000619` | the UI lock button, 27 x 27 at (6, 6): states `0x10000063` locked, `0x10000064` unlocked |
| `0x100006A3` | the move handle (a drag bar), 27 x 27 at (87, 6), shown only while the UI is unlocked |

The root names its parts by property (`gmRadarUI::PostInit`, VA `0x4DA990`): `UI_Radar_Radius`
(`0x1000002D`, 50 pixels), `UI_Radar_CenterPoint` (`0x1000002E`, a struct of x `0x1000002F` and y
`0x10000030`: 60, 60), the north `0x10000031`, south `0x10000032`, east `0x10000033` and west `0x10000034`
tokens, and the coordinates field `0x10000036`. The layout decoder keeps a struct's word members for this.

## Geometry

- The range is 75 m outdoors and 25 m inside (`CPlayerSystem::GetRadarRadius`, VA `0x55E5A0`), re-read
  every pass. The scale is the pixel radius over the range.
- Heading-up: a contact's offset in the player's frame (+x right, +y forward) lands at
  `x = trunc(dx * s + cx)`, `y = trunc(cy - dy * s)`.
- A contact at or past a metre inside the range (`dx^2 + dy^2 >= (range - 1)^2`) is left out, never pinned
  to the edge; `dz` plays no part. A contact 5 m or more above or below the player has its colour times
  0.65.

## Compass tokens (`UpdateCompassTokens`, VA `0x4D9CC0`)

Each token stays on a circle about the centre, as far out as its layout box's centre (inclusive box)
was. Only when the heading changes (the cache starts at 0), for heading `H` (compass degrees) and the
token's quarter `o` (north pi, east pi/2, south 0, west 3pi/2):

- `a = H * 0.017453292` (a float);
- the token's corner is `left = trunc((sin(a + o) * m + cx) - width / 2)` and
  `top = trunc((cos(a + o) * m + cy) - height / 2)`.

Facing east (`H = 90`) puts north on the left.

## Blips

- **Who is on it** (`AddObject`, VA `0x4DA660`): objects whose radar setting is 2, 3 or 4, not hidden (bit
  `0x80`) and not the player.
- **Colour** (`GetBlipColor`, VA `0x4D8350`): the server's blip colour 1 to 10 from the table below, else by
  kind (portal purple, vendor light yellow, attackable creature orange, other non-player white; a player
  white, red when PK, pink PK-lite, cyan admin, green in the player's fellowship). Each channel is written
  as `trunc(c * 255)`.
  The RGB values for 1 through 10 are `(.25,.66,1)`, `(1,.67,0)`, `(1,1,1)`, `(.75,.39,1)`,
  `(1,.25,.39)`, `(1,.66,.75)`, `(0,.5,.25)`, `(1,1,.5)`, `(0,1,1)`, and `(0,1,0)`.
  The explicit colours override the relationship and kind. An unknown nonzero colour appears white.
- **Shape** (`GetBlipShape`, VA `0x4D87C0`): a fellowship leader a triangle (apex up), a fellow an inverted
  triangle, an allegiance member a hollow 3 x 3 box, a mutual PK or PK-lite threat an X, else a plus. The
  allegiance test runs before the threat test, so an allegiance-linked PK or PK-lite contact keeps the box
  and uses its separately resolved colour.
- **Drawing** (`DrawBlip`, VA `0x4D9690`): single pixels written as they are, no blending:

  | Shape | Pixels |
  |---|---|
  | 1 circle | the point |
  | 2 box | the 3 x 3 ring |
  | 3 X | the point and its four diagonals |
  | 4 plus | the point and its four neighbours |
  | 5 triangle | the point and the three below it |
  | 6 inverted triangle | the point and the three above it |
  | 7 X-box | the ring and the four pixels two out on the diagonals |

  The drawing switch accepts shapes 1 through 7 and uses a plus for unrecognised shapes. The 2015
  `GetBlipShape` classifier does not select the X-box. The native producer follows the same precedence.

- The selected object adds a 7 x 7 square outline without its corners, in its own colour.
- **Order** (`gmRadarUI::DrawChildren`, VA `0x4DA380`): the elements, then the blips in list order, then the
  player: a green plus five pixels across at the centre, never dimmed.
- **Pointer** (`gmRadarUI::DrawObjects`, VA `0x4D9FE0`): the blip nearest the pointer within six pixels
  supplies the hovered object's name. Equal distances keep the earlier blip. A click on the blip
  selects its object.
- An admin's black fog (environ change 6) blanks the contact blips and their hit targets. The compass
  and the player's plus still draw. Remastered applies the same blip and hit-target rule, including
  over its dungeon map. See [radar offsets](../offsets/radar.md) for the render-state byte.

## Object-name tooltip

The radar's tooltip uses layout `0x21000041`, root `0x10000395` (`ToolTip_ObjectName`), and text
element `0x10000396` at (2, 1). The text's authored maximum width is 256 pixels.
`UIElementManager::StartTooltip` wraps the text and fits the root around it, keeping the template's
padding. The tooltip follows the pointer at (+32, +32) screen pixels with both coordinates clamped
inside the viewport. The retail manager starts with a 0.25-second delay and a 10-second duration.
Original View draws this layout at one texel per screen pixel and uses the current semantic contact
name. The tooltip takes no input. The timing and placement are the shared tooltip manager's
(`FAcRetailTooltipDisplay`, [ui-tooltips.md](ui-tooltips.md)).

## Coordinates line (`UpdateCoordinates`, VA `0x4D98E0`)

Shown only with the "coordinates on radar" option on and the player in an outdoor land cell; otherwise
hidden (the window keeps its size). The values are `(landcell - 1024) * 0.1 + 0.5` per axis, written
`"%.1f%s,%.1f%s"`, north/south first, with no space after the comma: `42.1N,33.6E`. A value of exactly zero
has no letter.

## Buttons

- The lock button toggles the global UI lock (`PlayerModule::LockUI`), which every floating window answers:
  locked hides the move handle, unlocked shows it.
- The move handle drags the radar while unlocked.

The lock button treats two quick clicks at the same point as two complete
press/release pairs. The second press must not be discarded as a separate
double-click gesture. In the paired generated-character 1024 x 768 crawler
control, stock changed the lock on the first release and restored it on the
second, without a pointer move. The native equivalent is Slate's
down/up/double-click/up sequence: its double-click event is the second down.
Each release ends capture; a release outside the button or loss of capture
must leave no pending lock press. Private observations are retained under
`AC/Reports/6719/w680-crawler-gaps-2026-12-04/` on the LAN NAS.

The native lock request must remain a toggle until the player-state owner
processes it. Two releases can occur before the presentation reads a new
player-state snapshot. Computing both desired values from that older snapshot
turns the pair into two identical assignments and loses the second toggle.
Process each request against the current player option 51, in request order.

## Original View's radar

The retail backend uses the bridge's radar snapshot. The native backend fills the same frame section
with the decoded objects and their current predicted transforms, the native selection, fellowship, and
player options. Its admin environment message (`0xEA60`) carries one little-endian 32-bit mode after
the opcode. Modes 0 through 5 clear contact blanking, mode 6 enables it, and ambient-sound messages
leave it in place ([admin-environs.md](admin-environs.md) has the fog and the sounds). Heading and offsets use the native player's pose. Coordinates use the outdoor cell id.
The connected player's current vitals and DAT-derived buffed maxima similarly feed the stacked vitals
model, independently of the view. Unknown vitals hide the bars.

The lock button changes the shared hosted UI lock. On the native backend it applies player module
option 51 immediately. The move handle shows while the HUD is unlocked. Mattekar's link status dot
leaves the HUD while the retail radar shows, and the System Menu's latency line still shows the link.
