# UI indicators window

How the 2015 client shows its floating indicators: the link, effects, vitae, burden and mini-game indicators and the
logoff button, in one small window over the game. The window's placement and saved options are in
[ui-layout-state.md](ui-layout-state.md); the pages the indicators open are panels of
[ui-panels.md](ui-panels.md)'s panels window; the logoff question is a dialog of [ui-dialogs.md](ui-dialogs.md). VAs
are from the disassembly.

## The window

`gmFloatyIndicatorsUI` (element type `0x10000052`, built on `gmIndicatorsUI`), layout `0x21000071`
(`classic_floatyindicators`), root `0x10000610`, 150 x 30, fixed size (minimum and maximum both 150 x 30). The gameplay
layout places it as `0x10000611` (`RootGameplay_FloatyIndicators_Field`, tag `INDI`, window id `0x0C`) at (0, 0),
shown.

Its children, 20 x 20 each in a row at y 5:

| Element | Name | x | Click action | States |
|---|---|---:|---|---|
| `0x100000F8` | LinkStatusIndicator | 5 | `0x10000009` | `0x11` green, `0x12` yellow, `0x13` red, `0x14` red |
| `0x100000F5` | PositiveEffectsIndicator | 25 | `0x10000006` | `0x01` lit, `0x0D` dark |
| `0x100000F6` | NegativeEffectsIndicator | 45 | `0x10000007` | `0x01` lit, `0x0D` dark |
| `0x100000F4` | VitaeIndicator | 65 | `0x1000000C` | `0x01` lit, `0x0D` dark |
| `0x100000F7` | BurdenIndicator | 85 | `0x10000005` | `0x0E`, `0x0F`, `0x10` by load |
| `0x100000F3` | MiniGameIndicator | 105 | `0x1000000A` | `0x01` lit, `0x0D` dark |
| `0x100000FA` | LogoffButton | 125 | none | a plain button (`0x01` up, `0x03` pressed) |

Each indicator has a `PressedOverlay` child (`0x100000F2`) whose pressed state (3) draws a darkening overlay. The frame
is a locked border set (`0x10000643` to `0x1000064A`) and an unlocked one of drag bars (`0x1000064B` to `0x10000652`);
the UI lock shows one or the other, and a move stores the corner as the radar's does (window `0x0C`). None of the
elements carries a tooltip and no indicator class sets one, so retail shows no tooltips here; the words live in the
pages the clicks open.

## The indicators

Each indicator is a button subclass that sets its own state and listens to the client's notices.

- **Burden** (`Update`, `0x4E7970`): the player's load, `InqLoad` (burden over capacity, the capacity Strength x 150
  plus 30 per burden augmentation, at most 300 per point). State `0x0E` below a load of 1 (or with no load to read),
  `0x0F` from 1 to below 2, `0x10` at 2 or more. It updates on each load change and each PlayerDescription. No number
  shows.
- **Vitae** (`Update`, `0x4E6C70`): lit (`0x01`) while the enchantment registry holds a vitae entry whose multiplier is
  below 1, else dark (`0x0D`). It updates on the vitae notice.
- **Effects** (`Update`, `0x4E76E0`): each lit while the registry holds a helpful (the positive one) or harmful (the
  negative one) enchantment, else dark.
- **Mini-game:** lit from the BeginGame notice (`0x4E70E0`) to EndGame (`0x4E7100`).
- **Link status** (`gmUIElement_LinkStatusIndicator`):
  - its link state starts at 1 (PostInit, `0x4E7360`);
  - `UseTime` (`0x4E7450`) reads the link more than every 4 seconds (`UpdateLinkState`, `0x4E73C0`): the connection's
    state and the seconds since the server was last heard from (the heartbeat). Not connected, or more than 40 s, is
    state 4; more than 20 s state 3; more than 5 s state 2; else 1;
  - `SetLinkState` (`0x4E7270`) acts only on a change: 1 shows `0x11` (green), 2 `0x12` (yellow), 3 `0x13` (red) and
    starts the flashing, 4 `0x14` (red, steady);
  - in state 3 `UseTime` turns the indicator yellow and red in turn every 0.75 seconds.
  The heartbeat is stamped at most every 2 seconds while the client hears from the server. The page the indicator opens
  says the same: green is a good link, yellow no packets for at least 5 s, red none for at least 20 s, and about 40 s
  without a packet disconnects.

## Clicks

An indicator's click sends its click action as a key press (`UIElement_Button::HandleButtonClick`, `0x472210`). By the
panels table these toggle the positive and negative effects pages (panels 4 and 5), the link status page (8), the
mini-game (9) and the vitae page (15); the burden's action `0x10000005` toggles Character Information. A live stock
control confirmed those destinations. The inactive effects, vitae and mini-game buttons are ghosted: dispatching
their raw input action bypasses the button guard and is not evidence that an inactive button accepts a click.

The logoff button (`ListenToElementMessage`, `0x4D3BF0`) ends the character session with a question
(`SendNotice_EndCharacterSession(1)`): `gmGamePlayUI` opens a confirmation dialog (`MakeLogoutConfirmationDialog`,
`0x4EC330`), one at a time, whose text is the client string table's (enum `0x10000001`)
`ID_Client_EndCharacterSessionConfirm`: "This will exit your character from the game world. Are you sure?" Yes leaves
the world for the character list; the game keeps running.

## How Original View hosts it

`UAcRetailIndicatorsDomain` draws the window from the player's DATs and hands it to the retail UI host as
`AcRetailUiWindow::Indicators`; the host places it, shows or hides it by the saved layout, and gives it its locked frame
or drag bars, as it does the toolbar. Each frame it sets:

- **Burden** from the Inventory model's encumbrance (`UAcUiInventoryModel::GetEncumbranceState`), which bands the load
  the way `InqLoad` does; no valid inventory reads as the lightest state. Both backends fill it: the bridge from the
  client's own qualities, the native session from the core's (`AcProjectCoreInventory`). The native session updates
  the inventory revision when the load or capacity changes, including a Strength change on its own.
- **Vitae** from the character model's vitae (`FAcCharacterVitae::bPresent`, a multiplier below 1).
  While lit, its button toggles the Vitae page, layout `0x21000020`, root `0x100001C1`, text `0x100001C3`.
  The installed client strings state the penalty and XP remaining to regain one percent, from that same model.
- **Effects** from the Magic model. Both buttons use the retail press and ghost states and toggle their
  [effects page](ui-effects.md) on a click.
- **Mini-game** from `UAcMiniGameDomain::IsInGame`. Its enabled button toggles the
  [Game Center page](ui-minigame.md), reopening the current game's presentation without joining or mutating a game.
  Outside a game it stays ghosted, as stock does.
- **Link** from the link status model (`UAcLinkStatusModel`), read on retail's 4-second cadence (at once for a window
  just built), with retail's bands and its 0.75-second flash. A reading that is not connected is lost; a connected one
  without a heartbeat age counts as just heard. Both backends publish the sample; the native one's heartbeat age is the
  time since the transport's last accepted packet (`re/offsets/link-status.md`, "Native backend"). **With no reading**
  (no sample or a stale one) the indicator keeps the state it shows, which for a window just built is green: retail's
  own state before its first reading, and what it would keep with no heartbeat news.
  Its button toggles Link Status, layout `0x2100001D`, root `0x10000167`, text `0x10000169`. The installed strings
  describe the indicator colors, loss to two decimal places and latency in whole milliseconds (`????` until known).
  The page refreshes every five seconds from the existing link telemetry, which already requests periodic pings.
- **Burden's click** toggles the existing Character Information page, the same Summary destination as its retail
  input action. It does not open Skills Management.
- **Logoff:** the button asks retail's question in the retail confirmation dialog over the windows; Yes calls
  `UAcBridgeInput::RequestLogoff`, the same return to the character list as Shift+Esc on either backend; No closes it.

All five indicator classes participate in the core button input path. The pointer states retain their live status
art, and status refreshes keep the pressed child overlay until release; a disabled or outside release sends no
click. These descriptors have no rollover art or tooltips, matching stock.
