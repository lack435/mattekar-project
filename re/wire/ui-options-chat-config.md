# Options window: the Chat and Config pages

The 2015 client's Options window (F11, the panels window's page 10) has four tabs: Gameplay, Character, Chat and Config.
This note covers the last two: what each row writes, where the value is kept, what the page's buttons do, and what
Original View honours. Per-window options in the player module are in [ui-layout-state.md](ui-layout-state.md); the
module's wire format is in [player-description.md](player-description.md#gameplay-options-archive) and its save-back
message in [player-state-actions.md](player-state-actions.md#character-options).

## The Chat page

| Element | Id |
|---|---|
| Page layout | `0x2100005C` |
| Page root | `0x1000050A` |
| Option list | `0x1000050D` |
| Apply, Reset, Defaults | `0x100001FC`, `0x100001FD`, `0x100001FE` |

`gmChatOptionsUI::PostInit` (VA `0x49F380`) takes the list's list box (`GetChildRecursive(0x1000050D)`) as the page's
option box, then builds the rows from the page's templates.

Chat and Config each author a separate vertical scrollbar with the same
element id, `0x10000201`, next to their own list. Both derive the track and
three-piece thumb from the vertical scrollbar template (`0x2100003E`,
`0x10000367`). On stock in Cragstone the blue thumb starts below the up
arrow. Paging the track and dragging the thumb advance it with the rows.
The hosted panel resolves the list's scrollbar within its page first, so
Chat and Config each size and move their own thumb.

### Rows

- **A filter per chat window**: a 64-bit flag group (`UIOption_CheckboxBitfield64`) bound to one chat window. Its
  property is the per-window option `0x1000007F` (u64, the window's text-type filter) with the `Chat_PropType` type, and
  its user data is the window id: the main chat `0x08` and the floating chats `0x02`-`0x05`.
- **Two opacity sliders**: resting and active. They write the global gameplay options `0x10000080` (resting) and
  `0x10000081` (active), f32 properties at the top level of the gameplay options archive (`Normal_PropType`,
  `PlayerModule::SetOption`). They are not the per-window struct's fields of the same names. The page keeps the two
  sliders as a pair (a two-way map of slider pairs, `DualHash<UIOption_Slider, UIOption_Slider>::add_internal` VA
  `0x49F3D0`), and resting stays at or below active, as `ChatInterface`'s setters keep them (below).

Each flag group's rows, in the page's order, and the filter bits each covers:

| Row | Bits | Shown for |
|---|---|---|
| Gameplay | `0x83912021` | the floating chats only |
| Combat | `0x00600040` | every chat window |
| Magic | `0x00020080` | every chat window |
| Area | `0x00001004` | every chat window |
| Tells | `0x00000018` | every chat window |
| Allegiance | `0x00040C00` | every chat window |
| Fellowship | `0x00080000` | every chat window |
| General | `0x08000000` | every chat window |
| Trade | `0x10000000` | every chat window |
| LFG | `0x20000000` | every chat window |
| Roleplay | `0x40000000` | every chat window |
| Society | `0x1_00000000` | every chat window |
| Errors | `0x04000000` | every chat window |

- **The check box** (`UIOption_CheckboxBitfield64::Refresh`, VA `0x485D80`): ticked when any of the row's bits is set.
  A ticked row shows the full image (`0x10000082`) when all its bits are set and the partial image (`0x10000083`) when
  only some are.
- **A toggle** (`ListenToElementMessage`, VA `0x485EA0`): `BitUtils::SetBitsOnOrOff` (VA `0x485B90`) sets or clears
  the row's bits only. Every other bit of the mask survives, including bits no row covers.
- **The store**: `Apply` (VA `0x4863B0`) writes the whole mask with `PlayerModule::SetChatWindowOption` (VA `0x5D66C0`)
  at once on each change. The chat window's `RecvNotice_GameplayOptionChanged` (VA `0x4F3D40`) takes the new filter at
  once. Only `0x1000007F` for the window's own id is taken there; a change of any other option, the opacities included,
  is ignored until the next login.
- **The page's defaults** (`SetDefaultValue`, VA `0x485B40`):

| Window | Default filter |
|---|---|
| Main chat `0x08` | `0x00000000_FBFFFFFF` |
| Floating chat `0x02` | `0x101C` |
| Floating chat `0x03` | `0x40C00` |
| Floating chat `0x04` | `0x80000` |
| Floating chat `0x05` | `0x78000000` |

The page's strings: its headings ("General Chat Options", "Main Chat Window", "Chat Window 1" to "4") and the
active slider's end labels ("Transparent", "Opaque") are in table `0x23000003`; each flag row's label and tooltip and
the sliders' ("Inactive Opacity", "Active Opacity") are in table `0x2300000D`, which also holds an "Admin Channels"
row the page does not show.

### Buttons

- **Apply**: every row saves its current value as its baseline (`SaveCurrentValue`, VA `0x485A90`), and the module
  goes to the server now as a `0x01A1` snapshot ([player-state-actions.md](player-state-actions.md)).
- **Reset**: every row returns to its baseline (`RestoreSavedValue`, VA `0x485AC0`).
- **Defaults**: every row takes the page's default (`RestoreDefaultValue`, VA `0x485B00`), which is written as a change
  but not saved; the module's usual 480 s save, the logoff or a later Apply sends it.

### The opacity finding

Live on the stock client (Frida), at login every gameplay window inquires the two global options with
`PlayerModule::InqOption` (VA `0x5D5E20`). The main chat and the four floating chats pass each value present to their
`ChatInterface` setters: `SetDefaultOpacity` (VA `0x4F4820`) for `0x10000080`, then `SetActiveOpacity` (VA `0x4F48A0`)
for `0x10000081` (the main chat's read sites are at VA `0x4D35C9` and `0x4D3603`). Every other window ignores them.

- **The setters** keep resting at or below active: `SetDefaultOpacity` raises the active value to the new resting one
  when it is lower, and `SetActiveOpacity` lowers the resting value to the new active one when it is higher. The value
  set wins.
- **Absent options**: the windows keep their built-in values: a floating chat 0.5 at rest and 1.0 active, the main
  chat 1.0 and 1.0.
- **Within the session** nothing changes: the change notice reacts to per-window options only, so a slider moved on the
  page shows at the next login.
- **The per-window fields** `0x10000080` and `0x10000081` in a window's struct are never read (#5387).

## The Config page

| Element | Id |
|---|---|
| Page layout | `0x21000029` |
| Page root | `0x100001FF` |
| Option list | `0x10000200` |
| Apply, Reset, Defaults | `0x100001FC`, `0x100001FD`, `0x100001FE` |

All three option pages' Apply, Reset and Defaults buttons share their ids; each page's are its own children.

The Config page's options are the client's own preferences on this machine, not the player module. The stock client
keeps them in `UserPreferences.ini` in the player's documents folder, under `Asheron's Call`: a `[Section]` line, then
`Key=Value` lines, CRLF line endings. A number is written `%.2f`, a check box `True` or `False`, a menu its choice's
name. Original View edits every row (#6484): a row Mattekar has a setting for edits that setting, the display rows edit
Mattekar's display settings, and every other row is retail's preference in that file.

| Row | Kept as | Retail default |
|---|---|---|
| Stereo / Mono | `accessibility.mono_audio` | Stereo |
| Sound effects, ambient and interface volume (and on/off) | `audio.world`, `audio.ambience`, `audio.interface` (below) | |
| Play sounds only when active | `Sound.PlaySoundOnlyWhenActive` | True |
| Camera stiffness | `Camera.Stiffness`, 0.2857 to 1 | 0.45 |
| Camera adjustment speed | `Camera.AdjustmentSpeed`, 5 to 80 | 40 |
| Field of view | `Render.FieldOfView`, 10 to 160 | 90 |
| Align to slope | `Camera.AlignToSlope` | True |
| Resolution | Mattekar's display resolution (below) | 800x600 |
| Full screen | Mattekar's display mode (below) | True |
| Sync to refresh | Mattekar's VSync | False |
| Brightness | `Render.ScreenBrightness`, -1 to 1 | 0 |
| Automatic degrades | `Render.AutomaticDegrades` | False |
| Graphics performance (the degrade bias) | `Render.GraphicsPerformance`, -1 to 1 | 0 |
| Degrade distance | `Render.DegradeDistance`, 0 to 100 | 50 |
| Landscape texture detail | `Render.LandscapeTextureDetail` | Medium |
| Environment texture detail | `Render.EnvironmentTextureDetail` | High |
| Texture filtering | `Render.TextureFiltering` | Trilinear |
| Landscape draw distance | `Render.LandscapeDrawDistance` | Medium |
| Building detail textures | `Render.BuildingDetailTextures` | True |
| Multi-pass alpha | `Render.MultiPassAlpha` | False |
| Mouselook sensitivity | `controls.look_horizontal` and `controls.look_vertical` (below) | 0.55 |
| Invert mouselook | `Input.InvertMouseLookYAxis` (Original View's own; Mattekar's `controls.invert_vertical` is the Remastered camera's) | False |
| Mouse turning | `Input.UseMouseTurning` | False |
| Chat font face | `UI.ChatFontFace` | Palatino Linotype |
| Chat font size | `OriginalViewChatFontSize` | |

The menus' saved names: `VeryLow`, `Low`, `Medium`, `High`, `VeryHigh`, `Extreme`; `Bilinear`, `Trilinear`, `Sharp`,
`Anisotropic`; `Arial`, `CourierNew`, `PalatinoLinotype`, `Tahoma`, `TimesNewRoman`. A name is read in any case; a
missing or unknown value reads as retail's default.

- **The on/off check boxes** mean "volume above 0". Unticking sets the volume to 0; ticking again restores the last
  value above 0, kept in memory only (no new persisted state). A volume at 0 shows unticked.
- **Mouselook sensitivity**: retail's slider runs 0.01 to 1 (default 0.55); Mattekar's look sensitivity runs 0.1 to 3
  (default 1.0). The page maps them piecewise linearly through three anchors, so each end and the two defaults meet:
  retail 0.01 is 0.1, retail 0.55 is 1.0 and retail 1 is 3.0.
  - Retail r at or below 0.55: Mattekar `0.1 + (r - 0.01) * 0.9 / 0.54`.
  - Retail r above 0.55: Mattekar `1.0 + (r - 0.55) * 2.0 / 0.45`.
  - The slider shows the inverse of `controls.look_horizontal`, and a change writes both look settings.
- **Full screen** is ticked for any mode that fills the display (Fullscreen or Borderless). Clearing it is Windowed;
  ticking it from Windowed is Borderless, which fills the display without a mode change.
- **Defaults** writes Mattekar's own defaults for its settings and retail's for the preferences. The display rows are
  left as they are: retail's 800x600 window would replace a size Mattekar picked for this machine.

### When a row takes effect

A stock Config row takes effect while it is edited, not at Apply. Each option control's element-message handler
(`UIOption_*::ListenToElementMessage`) applies the new value as it changes: the value goes to
`UIPreferences::ModifyPreference`, which announces it with the user-preference-changed UI notice. The renderer reads
its preferences every frame (`Render::UpdateFromPreferences`, called from `SceneTool::PrepareGraphicsDevice`), so the
camera, brightness, texture and draw-distance rows show their new value in the running world at once. The page records
each row's value when it is shown; Reset puts that value back and applies it, as does hiding the page (a tab switch or
closing the window). Apply makes the shown values the new record and saves them. The texture section below has a
captured instance: the drawn world changed before Apply while the file on disk did not.

### Screen Brightness

`Render::UpdateFromPreferences` (VA `0x54E460`) passes the saved slider value to
`RenderDeviceD3D::SetGamma` (VA `0x5A1C80`) on change. The device clamps the
effective value `b` to `[-0.2, 1.0]` even though the slider starts at `-1.0`.
For each encoded byte `i` from 0 to 255, the same lookup is used for red,
green and blue. The table entry is a 16-bit output level:

```text
base = 255 * i
ramp[i] = clamp(base - truncate_toward_zero(-2 * b * base), 0, 65535)
```

The routine submits the table to swap chain 0 with calibration disabled on
this preference path. The following entries were captured by running the
stock routine with a stub display device. Its three color tables matched.

| Saved brightness | Input 8 | Input 64 | Input 128 | Input 255 |
|---|---|---|---|---|
| -1 | 1224 | 9792 | 19584 | 39015 |
| 0 | 2040 | 16320 | 32640 | 65025 |
| 1 | 6120 | 48960 | 65535 | 65535 |

The ramp maps the fully composited Original View in encoded color. Use the
stock table in the game viewport, with output levels normalized by 65535.
Refresh while the slider is edited (see "When a row takes effect"), and again when Reset or leaving the page puts the
saved value back. Stock's D3D9 framebuffer
readback occurs upstream of the display ramp, so a capture reference for
each setting applies the measured table to the stock pixels afterwards.

The viewport source audit recognizes the ramp layer owned by the active
Original View, including at the default slider value.

### Client-local menus

The stock Config tab shows the following after pressing Defaults. Choices are in the order shown in the stock menus.

| Menu | Choices | Default |
|---|---|---|
| Landscape Texture Detail | Very Low, Low, Medium, High, Very High | Medium |
| Environment Texture | Very Low, Low, Medium, High, Very High | High |
| Texture Filtering | Bilinear, Trilinear, Sharp, Anisotropic | Trilinear |
| Landscape Draw Distance | Very Low, Low, Medium, High, Very High, Extreme | Medium |
| Chat Font Face | Arial, Courier New, Palatino Linotype, Tahoma, Times New Roman | Palatino Linotype |
| Resolution | Supported display modes, in increasing pixel count on the captured client | 800x600 |

`gmConfigUI::InitOptions` (VA `0x49E680`) adds the draw-distance menu for `Render.LandscapeDrawDistance` through
`PlayerOptionPage::AddMenuOption` (VA `0x4F3750`). That path gets the display labels from
`UIPreferences::InqEnumChoices` (VA `0x5DEAC0`) and the option values from `UserPreferences::InqChoiceValues`
(VA `0x438750`). The UI registers the label IDs with `UIPreferences::SetEnumChoices` at VA `0x404571`.
The IDs resolve in table `0x23000003`: `0x0B863FA7`, `0x0FFCC627`, `0x0C4F6F7D`, `0x0FCB9B28`, `0x08622368` and
`0x0BB47885`, respectively. The first five are shared with the texture menus. The renderer registers the corresponding
radii 3, 5, 8, 11, 15 and 25. The Config builder sets the default value to 8. Texture Filtering's Sharp also resolves
in table `0x23000003`, at `0x0135E400`.

The resolution menu takes mode labels and values from the display preference rather than a fixed UI string list.
Its built-in default value is `0x03200258` (width 800, height 600). Original View lists the engine's display sizes
(those the adapter reports, the desktop's and the one in use) as `WIDTHxHEIGHT`, smallest first.

### Texture and filtering options

The five texture controls in Rendering Quality Options preview in the running
stock renderer. On the hidden 1024x768 stock client in Sanamar, editing from
Very High / Very High / Anisotropic / detail off / multi-pass off to Very Low /
Very Low / Bilinear / detail on / multi-pass on changed the renderer's five
preference globals and the drawn world before Apply. The on-disk preferences
were byte-identical during that preview. Reset restored all five runtime
values. Apply commits the option values. This capture did not establish the
point at which stock flushes the preference file to disk.

Crossing the Very High environment tier presents a notice to confirm with Apply
and restart for the new high-resolution assets. The notice describes the HiFi
DAT attachment. The object texture level and its resource reduction update in
the current renderer. An available HiFi DAT and the Very High environment
value are both needed to select the HiFi member of a two-image source.

Both detail menus register the stock values `4, 3, 2, 1, 0` in display order.
`Render::UpdateFromPreferences` (VA `0x54E460`) updates a changed level's
reduction index to `max(value - 1, 0)` and flushes graphics resources unless a
display change is already doing so. Its landscape and environment values
are independent.

| Display choice | Value | Reduction index when applied | Landscape size shift |
|---|---:|---:|---:|
| Very Low | 4 | 3 | 4 |
| Low | 3 | 2 | 2 |
| Medium | 2 | 1 | 1 |
| High | 1 | 0 | 0 |
| Very High | 0 | 0 | 0 |

The size shift is applied to the terrain merge's base dimension before its
per-tile divisor and minimum size. Ordinary object textures have their own
per-class downshift and mip conversion. The adaptive graphics path can
also affect the effective landscape choice. The preview above recorded
landscape reduction index 3 both at Very Low and after Reset, while the
environment index went from 3 to 0. See
[Original View rendering](original-view-rendering.md#ordinary-object-textures)
for the object conversion and the existing landscape samples.

`RenderDeviceD3D::SetSamplerFilterMode` (VA `0x5A4460`) substitutes the
filter modes below for a caller requesting linear sampling. An explicit
point or no-mip request remains distinct. Anisotropic promotion of minification
and magnification is independently capability-gated. Stock stage-zero
device readback on Anisotropic reported anisotropic minification and
magnification, linear mip interpolation, maximum anisotropy 16 and zero LOD bias.

| Choice | Minification / magnification | Mip selection | Ordinary scene LOD bias |
|---|---|---|---:|
| Bilinear | Linear / linear | Nearest | Configured |
| Trilinear | Linear / linear | Linear | Configured |
| Sharp | Linear / linear | Linear | -1.4 |
| Anisotropic | Anisotropic / anisotropic where supported | Linear | Configured |

The Sharp bias comes from `RenderDeviceD3D::BeginScene` (VA `0x5A0D90`).
The other modes use the device's configured default, which was zero in
the sampled ordinary Anisotropic draw. Retail can set a temporary bias in
specific passes. Addressing (wrap or clamp) is still a per-surface choice.

`Render.BuildingDetailTextures` is labeled Environment Detail Textures in the
stock UI. On a change, `SmartBox::SetDetailTexturing` (VA `0x451E30`) uses
the region's Building and Environment detail surfaces, indices 1 and 2.
The setting clears or rebuilds those surfaces. It does not enable the separate
Landscape or generic Object detail slots. The region supplies each detail
surface and its tiling. The mesh uses base UV multiplied by that tiling for the
detail coordinate.

The installed Region `0x13000000` uses ImgTex `0x05001787` for both slots,
with image `0x06006D58` (256x256 ARGB) and tiling 4. In the live Sanamar
capture, enabling the option added an opaque textured draw with destination
color as the source blend factor and inverse source alpha as the destination
factor. Stage zero modulated texture and diffuse for both color and alpha.
The pass retained clockwise culling, fog and depth writes, used less-or-equal
depth and disabled alpha testing. Those draws were absent with the option off.

Multi-pass alpha is specific to clipmapped mesh batches. The installed batch
dispatcher (VA `0x59E5B0`) tests the option and batch flag `0x08`, queues its
additional draw in the first alpha list, then still draws its base pass. The
regular path when off still draws authored clipmapped materials. Live samples
of batches `0x08` and `0x09` retained the base pass with alpha reference 200,
greater-or-equal alpha testing, one/inverse-source-alpha blending, less depth
and depth writes. The extra draw disabled the alpha test and depth writes,
retained less depth and clockwise culling, and used
source-alpha/inverse-source-alpha blending. See
[the alpha-list trace](original-view-rendering.md#samples-depth-and-alpha)
for the queue order and depth, alpha-test and blend states.

### Dividers

The builder adds a divider row (template `0x10000217`, `PlayerOptionPage::AddSeperator` VA `0x4F3390`) before each
heading after the first, and one closing the list: `gmConfigUI::InitOptions` ends in a tail call to it. The Chat
builder does the same before each chat window's heading and at its end, as the Character page's builder does before
each of its headings after the first ([ui-options-character.md](ui-options-character.md)).

### Slider track clicks

An option slider is a horizontal scrollbar with no arrow buttons that moves to the point touched. A press on its track
takes the press's x less the track's left edge less half the thumb width (integer halving), clamps it to
`[0, travel - 1]`, and divides by `travel - 1`, where travel is the track width less the thumb width
(`UIElement_Scrollbar::PointToPosition`, VA `0x470C50`). The thumb's left edge is then placed at the track's left
plus `trunc(travel * position)`. A click therefore centres the thumb under the pointer, rounding toward the right.
On the 120 px opacity track with its 7 px thumb, stock clicks at 12, 30, 90 and 108 px into the track put the thumb's
left edge at 9, 27, 87 and 105 px (#6968).

## Original View

The Chat page's writes reach the same state the Remastered view reads.

- **Core** (`AcUiLayoutState.h`):
  - `SetUiWindowChatTextFilter` stores a window's whole filter.
  - `GetUiChatFilterRows`, `GetUiChatFilterDefault`, `ToggleUiChatFilterRow` and `FindUiChatFilterRowState` carry the
    page's rows, its defaults and the check box rules.
  - `FindUiChatOpacity` and `SetUiChatOpacity` read and write the two global options.
  - `SetUiChatRestingOpacity` and `SetUiChatActiveOpacity` are the setters' coupling.
  - `ApplyUiChatOpacity` is a window's login read.
- **Native session**: the player-state commands `FAcNativeChatFilterEdit` and `FAcNativeChatOpacityEdit` store the
  values in the module at once, as retail's page does, as previews (`FPlayerStateActions::PreviewChatOptions`): a module
  save (480 s, or another page's save) sends the page's values from before its first edit, so an unapplied edit never
  reaches the server. Apply (`FAcNativeOptionEdits` with `Page` Chat, `Apply`, `bSave`) commits them and sends the module
  when it changed; Reset (`Page` Chat, `Reset`) and the logoff restore them (`CopyUiChatOptions`). The host's entry
  points are `UAcRetailUiDomain::SetChatWindowFilter`, `SetChatOpacity`, `SaveChatOptions` and `ResetChatOptions`. The
  chat windows' routing reads the module's filters as they change.
- **Opacity**: the hosted chat windows use the global opacities as each PlayerDescription's options held them
  (`FAcRetailUiLayout::GetChatOpacity`), through their setters' rules. A change in the session shows at the next login.
  With the retail client the bridge publishes the client's own `ChatInterface` values, which already carry its login
  read.
- **Sound**: Original View's voices stay on the OriginalView bus and its crossfade, and each voice's level takes the
  volume of its category: the interface volume for an interface sound (`AC_SOUND_INTERFACE`), the ambience volume for
  the ambient path (`AC_SOUND_AMBIENT`) and the world volume for every other dispatch. These are the values Remastered's
  sound mix sets on its World, Ambience and Interface buses. A voice takes the volume when it starts; one already playing
  keeps its level.

### Original View implementation

`UAcRetailOptionsDomain` hosts both pages (`AcRetailOptionsChat.cpp`, `AcRetailOptionsConfig.cpp`), their rows built
from the Options container's row templates and the DAT strings above.

- **Chat**: a heading and the two opacity sliders, then a divider, a heading and a flag group per chat window (the main
  chat's 12 rows, each floating chat's 13), and a closing divider. A flag click writes the window's whole mask at once;
  the sliders keep the setters' coupling while dragged and write the pair on release. Apply, Reset and Defaults are
  retail's; leaving the page (a tab switch, the close) is its Reset. A window with no saved filter shows what it
  routes: every row for the main chat, the floating chat's default otherwise. With the retail client the page shows
  the client's published filters and a floating chat's opacities, ghosted: writing them would need a bridge op of its
  own.
- **Config**: the stock builder's (`gmConfigUI::InitOptions`) rows, order, control types and dividers under its six
  headings (Sound, Camera, Graphics, Rendering Quality, Input, UI), each label the UI preference's name in table
  `0x23000003`. No row is ghosted while the page can edit.
  - Mattekar's settings (the sound, mouselook and chat font size rows, and the display rows) edit its settings draft
    through `UMattekarSettingsSubsystem` (the Settings page's setters); the sound rows preview at once, the display
    waits for Apply. Apply is Settings' Apply (commit and save); a display change is kept at once, as retail keeps it,
    with no keep-or-revert prompt. Reset and leaving the page are Settings' Cancel. The draft is shared with Settings,
    so the rows are read-only while the System Menu is open. The chat font size menu offers the five sizes Mattekar
    has (retail's Huge has none).
  - Retail's preferences are read from `UserPreferences.ini` when the page is entered, held on the page while edited,
    and written by Apply (or Defaults), changed ones only, never on an edit or a hover (`AcCore::WriteUserPreferences`).
    Reset and leaving the page drop the edits.
  - The file is shared on purpose: it is the stock client's own, so either client sees the other's choices, and a
    player who goes back to the stock client keeps them. So the write leaves every byte it does not own as it found
    it: other keys and sections, comments, order, the BOM and each line's own ending (a new line takes the file's
    usual ending). On an edited key's line only the value changes; the key's spelling, the spacing and an inline
    comment (` ; ...`, which a read leaves out of the value) stay. It writes a temporary beside the file and replaces
    the file with it. A file that exists but cannot be read whole (held by a running stock client, say) is never
    replaced: Apply logs a warning and the edits stay on the page; a missing file is created.
  - What reads them. As stock's rows do, each takes the page's unapplied value while one is pending, and the file's
    again after Reset, leaving the page or Apply (`FAcRetailPreferenceReader`, over
    `UAcRetailOptionsDomain::RegisterPreferencePreview`; a write moves `AcCore::GetUserPreferencesRevision`):
    - `Render.LandscapeDrawDistance`: the native landscape's radius.
    - `Render.FieldOfView`, `Camera.Stiffness`, `Camera.AdjustmentSpeed` and `Camera.AlignToSlope`: the Original View
      game lens and follow camera ([camera](original-view-camera.md)).
    - `Render.ScreenBrightness`: the display ramp above.
    - The five texture rows: the native scene's texture detail, filtering, building detail and multi-pass alpha.
    - `Sound.PlaySoundOnlyWhenActive`: while Original View owns the audio, False keeps sound playing with the window
      in the background; True (the default) leaves the engine's background mute. Leaving Original View restores the
      engine's own setting.
    - `Render.AutomaticDegrades`, `Render.GraphicsPerformance` and `Render.DegradeDistance`: the native frame's
      particle degrade policy ([particles](original-view-particles.md#config-preference-mapping)).
    - `Render.EnvironmentTextureDetail` also picks the object texture source when the session starts.
    - `Input.UseMouseTurning` controls whether native Original View mouselook steers the character.
    - `UI.ChatFontFace` picks the installed retail bitmap font for the main and floating chat logs
      ([chat](ui-chat.md#log-font-face-and-size)).
    - The other preferences are kept for the stock client.
