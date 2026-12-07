# UI vitals windows

How the 2015 client shows the player's health, stamina and mana: one of two floating vitals windows, stacked or side by
side, chosen by a player option. The windows' placement and saved options are in
[ui-layout-state.md](ui-layout-state.md); how a meter fills and how the labels are formatted are in
[ui-panels.md](ui-panels.md). VAs are from the disassembly.

## The two windows

| | Stacked (`VITS`) | Side by side (`SVIT`) |
|---|---|---|
| Gameplay element | `0x100005FA` | `0x100006D5` (`RootGameplay_FloatySideVitals_Field`) |
| Window id | `0x0B` | `0x11` |
| Layout | `0x2100006C` (`classic_floatyvitals`) | `0x21000075` (`classic_floatysidevitals`) |
| Root | `0x100005F9`, type `0x1000004D` (`gmFloatyVitalsUI`) | `0x100006D4`, type `0x10000056` (`gmFloatySideVitalsUI`) |
| Size | 160 x 58; 160 to 610 wide, 58 tall | 460 x 26; 360 to 3000 wide, 26 tall |
| Meters (x, y) | (5, 5), (5, 21), (5, 37) | (5, 5), (155, 5), (305, 5) |
| Default box at 1024 x 768 | (432, 0) | (282, 0) |

The gameplay layout places both at (0, 0) with edges 3132 (centred along the top), neither marked hidden. Both content
layouts are the same apart from the root, the meter positions and the frame: every meter, label, fill part, art id and
state, element ids included. Each meter is 150 x 16:

| Element | Name | Fill art (left, middle, right) | Background art |
|---|---|---|---|
| `0x100000E6` | HealthMeter | `0x06007481`-`0x06007483` | `0x0600747E`-`0x06007480` |
| `0x100000EC` | StaminaMeter | `0x06007487`-`0x06007489` | `0x06007484`-`0x06007486` |
| `0x100000EE` | ManaMeter | `0x0600748D`-`0x0600748F` | `0x0600748A`-`0x0600748C` |

Each meter holds its label, a text field over the whole meter: `0x100000EB` (health), `0x100000ED` (stamina),
`0x100000EF` (mana). The side window's frame is a locked border set (`0x100006D6`-`0x100006DD`) and a set of bars
(`0x100006DE`-`0x100006E5`): its top and bottom sides drag it, its left and right edges and corners resize it, as the
stacked window's do.

Both classes derive from `gmVitalsUI` (type `0x10000009`), which does all the filling: on each PlayerDescription and
each quality change (`Update`, `0x4C0AB0`) it sets each meter to current / maximum, divided as floats and unclamped,
and each label to the string-table template with current and maximum (`120/150`). The colours are the fill art's;
nothing changes with the value. Each window starts at root state zero, showing numbers. The first left press selects
HideDetail (`0x10000006`) and still shows numbers. Subsequent left presses toggle its root between HideDetail,
which shows the numbers, and ShowDetail (`0x10000007`), which hides them and shows the heart, stamina and mana
glyphs in the `detail` overlays (`0x100004A9`). A right press leaves the display as it was. Each window keeps
its own choice until character logout. Both show numbers on the next entry.

## Player option 19

`SideBySideVitals` is player option 19, bit `0x200000` of the module's first options word
(`FPlayerDescriptionOptions::PrimaryOptions`); off by default, so the stacked window is retail's default.
`gmGamePlayUI::SetupChildren` (`0x4EAB50`) builds both windows and keeps both. When the option changes,
`gmGamePlayUI::RecvNotice_PlayerOptionChanged` (`0x4EAA30`) hides the one and shows the other: on shows the side window,
off the stacked one. Each window's player-module reader also sets its visibility from the option (the stacked one shown
when it is off, the side one when it is on), then reads its opacities and, unless the layout file opened, its saved
position and size by its own window id. Neither reads the saved visibility field (`0x1000008A`). So exactly one shows,
and each keeps its own saved box.

The player changes the option on the options page or with input action `0x1000013E`, which sets it to its opposite. It
is not an immediate option: it reaches the server in the deferred `0x01A1` options snapshot.

## How Original View follows it

`UAcRetailUiDomain` reads the option where it reads the UI lock (`ReadLayoutSource`), with no protocol change:

- the native backend: the session's player state, `FAcNativePlayerState::OptionBits` bit 19;
- the retail client: the message shadow's PlayerDescription options (bit 19 of `AcCore::GetPlayerOptionBits`, the
  `0x200000` primary bit), overridden by the bridge's player-option snapshot (`ValueBits` bit 19) once it is this
  player's. The bridge publishes every option's value, not only the writable ones, so a flip in the client shows.

`UAcRetailUiDomain::IsSideBySideVitals` gives it. `FAcRetailUiLayout` shows the two vitals windows by it, not by their
saved visibility, and places them again when it changes. `UAcVitalsWidget` draws the window it names
(`UpdateOriginalViewLayout`, checked each frame by `UAcVitalsDomain`): the stacked layout and root, or the side ones.
When the option flips while hosted it releases the one window from the host and hosts the other under its own element
id, filled at once by the same code, since the ids are shared. The host's bars and lock frame work from the window's
own layout, so the side window moves by its top and bottom and resizes in width only.
The hosted image handles left presses and sets the corresponding root state. The root passes that state down to
the label and glyph elements. Each layout keeps its own choice while the character is in the world.

The native Original View Character options page previews option 19. The new vitals window shows immediately.
Reset or leaving the tab restores the saved option. Apply keeps the choice for the deferred player-module save,
including on a clean logoff.

**Not hosted** (#5403):
- How the meters stretch when the side window is wider than 460 was not checked against retail.
- The label's string-table entry is assumed to be the stacked window's `cur/max` template.
