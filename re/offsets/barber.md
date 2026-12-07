# Barber (gmBarberUI)

Issue #2903. Retail's barber is the character creator again: the same `CharGenState` singleton,
the same `Sex_CG` option lists (CharGen DAT) and the same `gmCG3DView` preview. The bridge drives
the open retail page and Mattekar draws it. 2015 client, no ASLR; addresses below are VAs
(RVA = VA - 0x400000). "Live" means proved against a running client with
`re/tools/frida/barber_probe.js` / `barber_mutate_probe.js` (2026-10-10, an Aluvian male);
"disk" means disassembled from `acclient.exe`.

## Opening: StartBarber (game event 0x0075)

- `CM_Character::DispatchUI_StartBarber` 0x6A2BF0 -> `ClientUISystem::Handle_Character__StartBarber`
  0x565050 -> `CM_Character::SendNotice_StartBarberNotice` 0x6A3730 (notice 0x4DD27E) ->
  `gmBarberUI::RecvNotice_StartBarberNotice` 0x4E1B50.
- RecvNotice (disk): thiscall on the page's `gmNoticeHandler` subobject (**this = page + 0x5F8**),
  16 stack args, `ret 0x40`; entry `8B 44 24 40 8B 54 24 38`. It calls `InitializePage` 0x4E0CD0 on
  the page with the payload, `gmCG3DView::Update` 0x4EF660 on `[page + 0x64C]`, then the page's
  vtable slot +0x18 (show).
- Payload (ACE `GameEventStartBarber`): base palette, head object, hair texture, default hair
  texture, eyes / default eyes texture, nose / default nose texture, mouth / default mouth texture,
  skin palette, hair palette, eyes palette, setup, int bound (Empyrean: 1 = no levitation), int 0.
  `InitializePage` maps the DIDs back to CharGen indices (`ACCharGenData::Get*IndexFromID`,
  `GetHairColorFromID`, `GetSkinShadeFromID`, `GetEyeColorFromID`) into `CharGenState`.

## The page (gmBarberUI, 2152 bytes; field offsets disk + live)

| Offset | Field |
|---|---|
| 0x000 | vtable 0x7C0118 (live) |
| 0x5F8 | `gmNoticeHandler` subobject (RecvNotice's this) |
| 0x5FC | `CPlayerSystem*` |
| 0x600 / 0x604 | rotate clockwise / counter-clockwise buttons |
| 0x608..0x618 | hair / eyes / nose / mouth / skin spin buttons |
| 0x61C / 0x620 | Apply / Cancel buttons |
| 0x624 / 0x628 / 0x62C | option 1-3 check boxes |
| 0x630 | shade scroll bar |
| 0x64C | `gmCG3DView*`; the preview `CPhysicsObj*` is at view + 8 (live) |
| 0x654 | current colour part (SetColor's part) |
| 0x65C | rotating (byte) |
| 0x690 | `m_tChoices[9]`, 24 bytes each: `{int count, int current, int colorCount, int currentColor, double shade}`; index 0 = hair, 1 eyes, 2 nose, 3 mouth (4/5 unused, 6-8 clothing) |
| 0x768 | current part (EParts: HAIR 1, EYES 2, NOSE 3, MOUTH 4, SKIN 5) |
| 0x76C | colour wheel `[9]`, 28 bytes each `{r, g, b, color elem, pointer elem, graphic, part}` |

Live (Aluvian male): hair 51 choices / 4 colours, eyes 19 / 8, nose 20, mouth 42. The page's own
`m_tChoices` current colour and shade can lag `CharGenState`; Apply builds from `CharGenState`.

## The state it edits (CharGenState = `[[0x47119C] + 0x2C]`, live)

Heritage +0xD4, gender +0xD8, eyes strip +0xDC, nose strip +0xE0, mouth strip +0xE4, hair colour
+0xE8, eye colour +0xEC, hair style +0xF0, headgear style +0xF4 (-1 while barbering), skin shade
+0x148 (double), hair shade +0x150 (double), `ACCharGenData*` (the catalog) +0x254. These are the
fields and catalog `bridge/src/preworld_creation.cpp` already reads for character creation; only
its gate (UI mode CHARACTER_GENERATION) and its preview source (the CharGen page + 0x668) differ.

## Controls (`gmBarberUI::ListenToElementMessage` 0x4DFEF0, disk)

thiscall(this, msg*), `ret 4`; `msg[0]` = message / element id, `msg[2]` = 1 for a click. Element
ids above 0x10000321 dispatch through the byte table 0x4E0CA4 / jump table 0x4E0C78:

| Element | Case |
|---|---|
| 0x1000059E..0x100005A2 | hair, eyes, nose, mouth, skin spin: next choice (wraps), writes `CharGenState` and `m_tChoices[part].current`, then `SetSelection(part)` |
| 0x100005A4 / 0x100005A5 | rotate (`Rotate` 0x4DF1B0) |
| 0x100005A6 | **Apply**: `GetCharGenResult`, setup and body-option handling (`CPhysicsObj::SetMotionTableID`, flame / crown scripts), `ACCharGenData::GenerateBaseAppearanceData`, then `CM_Character::Event_FinishBarber` 0x6A2CE0 (its only call site, 0x4E0BC0) |
| 0x100005A7 | **Cancel**: page vtable +0x18 with 0 (hide). Sends nothing. |
| 0x100005C9 | a body-option check box (heritage / setup checks, `gmCG3DView::Update`) |

Lower message ids: 0x1000030A spin arrows (by the spin's id), 0x1000030F..0x10000317 the nine
colour swatches (`SetColor(index)`), 0x10000321 the shade scroll bar (`SetShade(double)`).

## Calls

- `gmBarberUI::SetSelection(part)` 0x4DFA80: thiscall, `ret 4`; entry `81 EC E8 01 00 00 53 55`.
  Reads `CharGenState`, rebuilds the part's colours (`DoColorSpots`, `DoGradDisk`) and calls
  `SetShade` / `SetColor`, which update the preview. **Live:** hair style 3 -> 4 then
  `SetSelection(1)` changed preview part 16 from GfxObj 0x01004802 to 0x0100480E; restoring 3
  restored every part.
- `gmBarberUI::SetColor(index)` 0x4DF7D0 and `SetShade(double)` 0x4DF060: `CharGenState` setters
  then `gmCG3DView::Update`.
- `gmBarberUI::ListenToGlobalMessage` 0x4DF2B0: thiscall(this, msg, arg), `ret 8`, entry
  `83 7C 24 04 03 75 0F`; msg 3 is the frame tick it rotates on. A probe can take `this` there.

## Pressing Apply and Cancel (live)

A synthetic click through the page's own handler works: `gmBarberUI::ListenToElementMessage(page,
msg)` with a zeroed message `{element id, button element (page + 0x61C Apply / + 0x620 Cancel), 1}`.
The base handler (`UIElement::ListenToElementMessage` 0x462420) acts only when `msg[1]` is the page
itself, so a button's message falls through harmlessly. `re/tools/frida/barber_button_probe.js`:
- Cancel: `UIElement::IsVisible` (0x4603A0, thiscall -> bool) went 1 -> 0; nothing sent.
- Apply after hair style 3 -> 4: the page hid, and the server's ObjDesc moved the in-world
  player's head (part 16) from GfxObj 0x01004802 to 0x0100480E (`read_object`), i.e. retail's
  FinishBarber carried the edited look and ACE accepted it.

`ListenToGlobalMessage` keeps ticking while the page is hidden; `IsVisible` is the open test.

## Closing

Cancel hides the page locally; ACE leaves `BarberActive` (PropertyBool 122) set until the next
FinishBarber or login. On Apply the server validates every field (silently ignores an invalid
one), broadcasts the ObjDesc and clears `BarberActive`; the ObjDesc only refreshes the preview
(`RecvNotice_PlayerObjDescChanged` 0x4DF040), and Apply's handler hides the page.

## Body options (disk)

Element 0x100005C9's case (0x4E06F2) reads option 1's check box (`[page + 0x624]`, its state
attribute at +0x400: 6 = checked) and `GetCharGenResult` (+4 heritage, +8 gender), picks the
alternate setup and writes it to `[page + 0x64C] + 0x3C` (the view's alternate setup), then
`gmCG3DView::Update`:

| Heritage | Option 1 | Setup pairs (globals, by gender) |
|---|---|---|
| 11 Undead | flame | 0x81C910 -> 0x81C914 / 0x81C918 -> 0x81C91C (gender 2), 0x81C8F8 -> 0x81C8FC / 0x81C900 -> 0x81C904 |
| 5 Umbraen | shadow crown | 0x81C938 (gender 2) / 0x81C928 |
| 10 Penumbraen | shadow crown | 0x81C958 (gender 2) / 0x81C948 |

Empyrean's bound/levitating motion table is set in Apply's handler (`SetMotionTableID`), from
option state read there.

**Live (2026-10-10, new test characters):** every heritage with an option shows exactly one check
box, box 0 (`option_mask` 1 from the visible boxes), unchecked for a new character, and **checked
takes the effect away**:
- Umbraen male: unchecked preview setup 0x0200196F (ACE `UmbraenMaleCrown`), checked 0x02001A5F
  (`UmbraenMaleNoCrown`); the Penumbraen pairs follow the same `*NoCrown` table.
- Empyrean male: checked and applied, the in-world idle went from animation 0x03000C37 (float) to
  0x03000001 (the bound human idle): checked = bound, no levitation (ACE's option_bound = 1).
- Undead: the same box and case, mapping to the `*NoFlame` setups (not exercised live).
So the player-facing labels are "No shadow crown", "No flame", "No levitation".
- Whether `InitializePage` sets the player's waiting state (`ACCWeenieObject::SetWaitingState`
  is called near RecvNotice's end in chorizite's call sites).

## The bridge driver (v139, live)

`bridge/src/barber_capture.cpp` learns the page from RecvNotice (its own detour), and between
frames (`AcBridge_TickBarber`, before the pre-world tick) publishes `AcBarberSession` (open =
`IsVisible(page)`; body options = the visible check boxes, on = state 6) and applies UE's request.
`preworld_creation.cpp` publishes the open page through the creation channels
(`*_BARBER` flags; the echo's appearance fields; the preview read from `[page + 0x64C]`).
Verified against an Aluvian male with a scratch mailbox writer: CHOOSE hair style 4 -> 5, hair
colour 0 -> 2, eye colour 3 -> 5, SHADE hair 0.3846 -> 0.75 and skin 0.8 -> 0.5 each showed in the
echo with a new state generation; CHOOSE hair style 99 (of 51) came back REFUSED with nothing
changed; CANCEL hid the page (session OPEN cleared, creation channels back to unavailable).
