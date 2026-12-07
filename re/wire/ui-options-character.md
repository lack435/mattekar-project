# Original View Character options

The Options tab container is layout `0x2100002B`. Character is tab
`0x1000020E`, showing page `0x10000211` from layout `0x21000028`,
root `0x100001F9`. The page's list is `0x100001FA` and its vertical
scrollbar is `0x100001FB`. Apply, Reset and Defaults are `0x100001FC`,
`0x100001FD` and `0x100001FE`. The layout supplies the button labels.

`PlayerOptionPage` uses templates from the Options tab container. These
are runtime DAT references. A row's controls are scoped to that row even
when another template instance has the same control IDs.

| Row | Template | Field IDs |
|---|---|---|
| Heading | `0x10000216` | template root |
| Separator | `0x10000217` | none |
| Check box | `0x10000218` | toggle `0x10000219` |
| Slider | `0x1000021A`, `0x1000021D` with end labels | label `0x1000021B`, slider `0x1000021C`, min/max `0x1000021E`/`0x1000021F` |
| Check box and slider | `0x10000220`, `0x10000221` with end labels | toggle and slider fields above |
| Drop-down | `0x10000222` | label `0x10000223`, menu `0x10000224` |
| Flag group | `0x10000520`, child `0x10000521` | each child's toggle `0x10000219` |

Stock F11 opened the Options container on the generated Sanamar
fixture. Selecting Character and clicking Keep Combat Targets in View
changed player option 7 from false to true before Apply. Reset restored
false. Repeating the toggle and moving to Gameplay also restored false.
The page tracks the saved and current values separately. Apply saves the
current player module (`PlayerOptionPage::SaveCurrentValues`,
`0x4F3370`). Defaults restores the indexed option defaults through the
control's normal setter. Apply and Reset are enabled while a row differs
from its saved value.

The page lists 50 indexed check boxes in six sections; the last is
option 52, Listen to PK death messages (label `0x0D16E9A3`), one past
the options the 2015 enum names. Its heading, label and tooltip keys
resolve through table `0x23000003` (retail table enum `0x10000003`).
The Character page does not use the other row types. Every check box
has a Mattekar player-option definition (`AcPlayerOptionCatalog`), so
no row is ghosted on either client: the retail bridge publishes and
writes every option the page shows (0-48, 50 and 52; #7119).

### Who reads each option

The native session stores every index 0-52 in the player module and
sends a change as retail does: at once (`SetPlayerOption`) for 0, 1, 2,
15-18, 25, 27, 35-39, 42, 43, 46, 47 and 49-52, otherwise with the next
module save. What reads the value:

- **Mattekar's native client already**: 0, 7 and 13 (combat), 4 and 48
  (below), 5 (Persistent at Day), 8 and 21 (below), 10 (run by default),
  14 (selection markers), 15 (a new fellowship's experience sharing),
  19 (vitals), 20 (radar coordinates), 25 (charge
  attack), 26 and 34 (crafting), 33 (chat timestamps), and the chat
  rooms' listen options 27, 35-38 and 46, whose immediate change the
  server answers by joining or leaving the room ("You have entered the
  Roleplay channel.").
- **The client itself, in retail**, through its `PlayerModule`
  predicates: 11 Stay in Chat Mode (`ChatInterface::HandleEnterKey`: the
  entry keeps the focus after Enter sends the line), 12 Advanced Combat
  Interface (`ClientCombatSystem::SetCombatMode`), 22 Disable House
  Restriction Effects (`ACCWeenieObject::CanMoveInto`), 41 Main Pack
  Preferred (`CPlayerSystem::PlaceInBackpack`) and 45 Confirm Volatile
  Rare Use (`ItemHolder::UseObject`). Mattekar's native client acts on
  11, 12, 41 and 45 (below); 22 waits for the native house barrier
  (#6532).
- **The server**: the rest (1-3, 6, 9, 16-18, 23, 24, 28-32, 40, 42-44,
  47, 50, 52). Mattekar's part is to send the value; what it changes is
  the server's (who may give, trade or invite you, what others see of
  you, your helm and cloak).

### Advanced Combat Interface (option 12)

The combat system reads the option only when the combat mode changes
(`ClientCombatSystem::SetCombatMode`, which also runs for a mode the
server forces), so a change made in a melee or missile stance applies
from the next stance. With it latched on:

- **Press.** The attack starts without a target: the "You must select
  a valid combat target before attacking" check is skipped
  (`StartAttackRequest`).
- **Build.** Once the stance is ready the build opens the separate power
  bar (`BeginPowerbar` with mode 2, advanced combat) instead of the
  combat panel's meter (mode 1); the level climbs while the key is held
  and nothing goes at the slider's power (`UseTime` only raises it).
- **Release.** The attack goes at once at the level reached, not the
  slider's power (`EndAttackRequest`). The target is taken then; with
  none the client prints the message above and sends nothing
  (`ExecuteAttack`). A release before the stance was ready to build
  sends nothing.
- **Bar.** The power bar shows the released power until the server's
  reply, then closes (`FinishPowerbar`). The combat panel's meter takes
  levels for mode 1 only (`gmCombatUI::RecvNotice_SetPowerbarLevel`), so
  it is still while the advanced bar carries an attack.

### Stay in Chat Mode (option 11)

Enter in a chat entry sends the line and, with the option off, gives
the keyboard back to the game. With it on the entry keeps the keyboard,
sent or not (`ChatInterface::HandleEnterKey`). Mattekar reads it in
Original View only, the one presentation that shows the option; Escape
still leaves the entry.

### Main Pack Preferred (option 41)

A pick-up (using a world item, the pick-up command, or a world item
dropped on the shortcut bar) goes to the pack the inventory window has
open (`CPlayerSystem::PlaceInBackpack`, which starts from the open
container). With the option on it goes to the main pack instead.
Mattekar takes the open pack from Original View's inventory window; the
Remastered inventory keeps pick-ups in the main pack. When the open pack
cannot take the item, the main pack and then the first side pack that
can are tried, as before.

### Confirm Volatile Rare Use (option 45)

Using an item whose description flags carry `0x10000000` (a volatile
rare) for its own use, with the option on, asks "Are you sure you want
to use this rare item?" first (`ItemHolder::UseObject`, then
`ClientUISystem::UsageConfirmation_VolatileRare`, a yes/no callback
dialog); yes sends the use. It is the same question path as the
player-killer altars, which retail asks about before this check. A pick-up
or wield of a rare is not asked about.

The native session publishes the attack's `power_bar_mode` as 2 for the
build and the wait for the server, and 1 otherwise.

The Character page shares its indexed options and defaults with the
Remastered Gameplay settings. [Side by Side Vitals](ui-vitals.md#player-option-19)
is exposed on the Character page for the retail HUD. `AcPlayerOptionCatalog` owns the inversion
between player-facing labels and native bits. The native session owns
changes, save timing and the next authoritative snapshot.
The native session keeps the old bits for previews, including both bits
when a fellowship setter changes its paired option. Periodic and
unrelated player-module saves use the saved bits until Apply. At clean
logoff the session consumes queued edits, restores any remaining preview,
and saves the resulting module before it leaves the world.

## Presentation switches

Display 3D Tooltips is indexed option 8 (first player-module word, bit
`0x100`). It gates the world viewport's object tooltip, not inventory or
UI-control tooltips. Turning it off removes an already-visible world
tooltip. See [world tooltips](ui-tooltips.md).

Display Spell Durations is indexed option 21 (first player-module word,
bit `0x800000`). `EffectInfoRegion::Update` (`0x4F2860`) reads
`PlayerModule::SpellDuration` (`0x5D4110`) before writing an active-effect
row's countdown. It does not remove the effect or change its lifetime.
Both Mattekar views honor this switch in their active-effect lists;
Remastered's selected-effect detail also omits its countdown when off.

Disable Most Weather Effects is indexed option 4 (first player-module
word, bit `0x10000`). `PlayerModule::DisableMostWeatherEffects`
(`0x5D3BD0`) controls `SmartBox_EnableWeather` (`0x451E10`). The sky's
weather-only objects and after-sky weather pass are suppressed while the
ordinary sky, clock and lighting remain. Native publication already
projects this gate through `AC_WEATHER_ENABLED`, which controls Remastered
precipitation. Native Original View has no after-landscape weather pass
yet; the checkbox still previews and saves the same authoritative option.
This is separate from the Remastered Weather Effects quality setting and
does not disable distance fog.

Disable Distance Fog is indexed option 48 (second player-module word,
bit `0x200000`). `PlayerModule::DisableDistanceFog` (`0x5D43D0`) controls
the user-disable flag in `ACRenderDevice::SetFFFogUserDisabled`
(`0x5A4010`). `LScape::UseTime` (`0x5062E0`) retains the sampled fog
parameters while the device does not apply fog. This is independent of
the system-disable flag used for other rendering passes. Mattekar reads
the current player's option for both landscape and entity fog in
Original View and the weather-owned height fog in Remastered. Colors,
weather, sky, draw distance and culling stay unchanged; restoring the
switch uses the current fog parameters.

All four switches use the ordinary native preview/Apply/Reset path above.
Reading a published value is independent of whether the retail bridge
mailbox supports editing that option; its write allowlist covers every
option on this page (#7119).
