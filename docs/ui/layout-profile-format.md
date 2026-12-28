# Layout profile format

Mattekar keeps a HUD and window layout per character (ADR 0046 section 5).
This page is the contract for the files: they are persisted player data, so the format is
versioned and changes are additive. The code is `FAcLayoutProfileStore` and
`AcLayoutProfileFormat` (`ue/Plugins/AcBridge/Source/AcBridge/Public/AcLayoutProfileStore.h`).

## Where the files live

```
Saved/Mattekar/Accounts/<account token>/Layout/
    default.json           the account default
    <GID %08X>.json        one character's profile, e.g. 50000014.json
    *.json.lkg             last-known-good copy of each, written by the store
    legacy_seed.done       marker: a seed (new-account layout or legacy layout) was considered
Saved/Mattekar/Layout/legacy_hud_layout.json   the one-time migration seed
Saved/Mattekar/Layout/new_account_default.json the machine's layout for new accounts (#8052)
```

The account token comes from `MATTEKAR_ACCOUNT_SCOPE` (`AcLocalSettingsScope::ResolveAccountScope`):
`LocalDefault` for a manual or editor launch, `v1-<16 hex>` for a launcher-scoped account.
An invalid token is a read-only scope: it uses the layout for new accounts, else the seed, in
memory as its account default and writes nothing. Every file is written through `AcUtil::AcWriteFileAtomically` (temporary,
flush, rename), then copied to its `.lkg`.

## Document

```json
{
  "schema": "mattekar.ui.layout",
  "version": 1,
  "inherits": true,
  "panels": {
    "Radar": {"anchor": [0.91, 0.12]},
    "Map": {"anchor": [0.5, 0.5], "size": [900, 640]},
    "Chat.Combat": {"detached": true}
  },
  "character": "Ander"
}
```

| Field | Type | Meaning |
|---|---|---|
| `schema` | string | Always `mattekar.ui.layout`. |
| `version` | integer >= 1 | This build writes 1. A higher version loads read-only (see below). |
| `inherits` | bool, default true | A character panel without its own entry follows the account default. `false` means the game default (the authored layout) for every panel without an entry. Ignored in `default.json`. |
| `panels` | object | Keyed by panel id (the `AcUiPanelRegistry` ids, and `Mod.<id>` for a mod panel that reuses a first-party id). |
| `panels.<id>.anchor` | [x, y], each in [0, 1] | The frame's centre as a fraction of the viewport. Written with four decimals. |
| `panels.<id>.size` | [w, h], each in (0, 16384] | A resizable frame's size in layout units. Written with two decimals, and at least 0.01. For the item shortcut bar (`ItemShortcuts`, #2528) it is the slot area inside the bar's padding, in whole 58-unit slots (columns x rows, up to all 17 shortcuts; [348, 58] is the default 6x1); a size between slots is rounded to the nearest on read. For the spell bar (`ActionBar`, #2528 S2) it is the slot area in whole 54-unit slots (columns x rows, as many as the canvas holds; [648, 54] is the default 12x1). See "Slot bars" below. For the experience bar (`Experience`, #2660) the width is a share of the viewport's width, not layout units: see "Experience bar width" below. |
| `panels.<id>.detached` | bool | `Chat.<tab id>` (`Chat.Combat` for the default Combat tab): that chat tab is dragged out of the strip, its own window (see "Chat tabs" below). `ActionBar.<n>` (#2590): spell tab n is a split spell bar window's main tab (see "Spell bar mode and tabs" below). A contextual window (`Vendor`, `ExternalContainer`, `CraftingSalvage`, `HousingContext`): the player dragged it away from the Inventory, and it opens at its `anchor` (see "Docked windows" below). |
| `panels.<id>.visible`, `.scale`, `.opacity` | bool, number >= 0, number in [0, 1] | A HUD element's look (ADR 0046 P5-3), set in Edit HUD. See "HUD element look" below. |
| `panels.<id>.options` | object | A panel's own options (#2402, #7752): the vitals' `layout` and `style`, the fellowship's `stamina` and `mana`, the spell bar's `scroll`, `arrows` and `tabs`, the Inventory's `icon_size`, the Magic window's `component_filter` and `component_sort` (#7798), the experience bar's `mode` (#8324), and the Radar's `remote_arrow` (#8743). See "Element options" below. |
| `panels.EffectPins.pins` | array of 0-8 pin objects | The effects the character pinned to the HUD (#2190), in pin order. See "Effect pins" below. |
| `panels.ActionBar.spellBarMode`, `.spellTabs` | string; array of 1-8 tab objects | The character's spell bar mode, Single or Split, and its spell tabs' arrangement (#2590). Read leniently. See "Spell bar mode and tabs" below. |
| `character` | string, 1-64 characters | A character file's character name, as the game gives it (ADR 0046 P5-4, the user's Q10(a) on #2304). Optional and additive: a file without it is still version 1. See "Character names" below. |

Any other field, at the top level or in a panel, and any panel id this build does not know
are kept and written back unchanged.

## HUD element look

ADR 0046 P5-3 applies the three fields that version 1 reserved, so the format stays version 1. The
reader accepts what it always did (`visible` a boolean, `scale` any finite number >= 0, `opacity`
in [0, 1]); a value is kept and written back exactly as read, and the game applies it clamped:

| Field | Absent | Applied | Edit HUD writes |
|---|---|---|---|
| `visible` | shown | `false` collapses the element's frame (it takes no clicks); in Edit HUD it is a faint placeholder named "... (hidden)" | `false` only; showing it again removes the field |
| `scale` | 1 | clamped to 0.75-1.5 and rounded to a step of 0.05; drawn scaled about the slot's alignment point (the centre of a saved place, the zone's corner for an element in its zone), then moved the least that keeps it on the viewport | steps of 0.05; 1 removes the field |
| `opacity` | 1 | clamped to 0.25-1.0 and rounded to a step of 0.05; multiplies everything the element draws, so a panel fill ends at `ac.Ui.PanelOpacity` times it | steps of 0.05; 1 removes the field |

They apply to HUD elements only (never a window). `visible: false` applies to Chat and its tab windows
(`Chat`, `Chat.<tab id>`) too since #8565: a hidden one still takes its lines. It is ignored for the notifications and
the world tooltip, and `scale` for an
element with a free resize (Chat, the user's Q6(a) on #2304); a slot bar keeps its `scale` beside its
`size` (#2528). Placement and the layout check use the scaled size. A setter is copy-on-write like a move (the first change copies the entry the
element followed).

## Slot bars

The item shortcut bar (#2528) resizes in Edit HUD by its top-right grip, so it grows up and right from its
bottom-left corner, in whole slots: `size` is its slot area, columns x rows of 58-unit slots, filled across each
row with no scrolling and showing up to all 18 shortcuts (at most 18 columns, and no more rows than the
columns need: 9 at 2 columns). A resized bar is a placement like a drag (`anchor` and `size`); dropped on its home
zone it keeps its `size`, and nothing else moves out of its way (an overlap shows Edit HUD's warning outline only).
Its `scale` applies beside its `size`. Reset element and the toolbar's Reset put it back at 6x1.

The spell bar (#2528 S2) resizes the same way, in whole 54-unit slots, from 1x1 to as large as the room the
canvas has (the player's call: no fixed cap; a hand-edited size reads at most 64x64): `size` is its slot area, the cells it shows. Its `scroll` option (below) says how it fills and
scrolls: sideways, each column top to bottom and then the next, the rows from its height (one row is the bar as it
always was: [648, 54], the 720 bar); up and down, each row left to right and then the next, the columns from its
width (one column is an edge bar). Empty slots fill the cells shown. On one sideways row as wide as the tab strip its
spell arrows sit at the row's ends; otherwise they flank the tab strip over the grid, and on a bar narrower than the
strip the header is a "< n >" tab stepper with the spell arrows on a line under it (no drop on another tab's number
there). Its `scale` applies beside its `size`. In melee and missile stance the combat pane keeps its 720 width,
centred where the bar is placed; the grip shows in spell stance only. Reset element puts back the 12x1 bar.

## Experience bar width

The experience bar (#2660) resizes its width in Edit HUD by a grip above its right end; its height stays 8 (12 while
it shows luminance over XP, #8324, which the saved height does not change). Both
ends move, so it keeps its centre: a resize is a size only, never a placement (it keeps its zone, or its saved
`anchor`). Its `size` is `[share, 8]`: the bar's width as a share of the viewport's width, in whole percents (0.2 to
the width less a 24-unit margin at either end: 0.96 at 1280 units wide), so it keeps its proportion at every
resolution and UI Scale. With no `size` it is two thirds wide (the default, which the game never writes: a move at
two thirds writes no `size`). A share outside the bounds is applied clamped to what the viewport fits and kept as
read; a width over 1 is not a share and reads as two thirds. Its `scale` applies beside it. Reset element and the
toolbar's Reset put it back at two thirds.

```json
"Experience": {"size": [0.5, 8]}
```

Edit HUD's Reset element removes the character's entry for that element, so it follows the account
default again, or the game default when the character file has `inherits: false` (its menu says
which: "Reset to account default" when the account default has an entry for it, else "Reset to game
default"). An entry that also carries Chat's `tabs`, the effect `pins`, a `detached` flag or a field this build
does not know (#2402: a later build's) keeps them, and its place and look (its `options` included) become a copy
of the account default's entry when that is what the menu says it follows, else none (a snapshot, as a first move
copies; the kept entry no longer follows later account default changes for that panel).

## Element options

#2402, within version 1: the options a HUD element offers in Edit HUD's element menu beside its look, a
choice stepper each under Opacity. They live in the element's entry as one object, so they follow the account
default, Copy layout from and Save as account default like the look, and copy on write like a move.

```json
"Vitals": {"options": {"layout": "horizontal"}}
```

| Element | Member | Values | Absent |
|---|---|---|---|
| `Vitals` | `layout` | `stacked`, `horizontal` | `stacked` |
| `Vitals` | `style` | `standard`, `compact` | `standard` |
| `Fellowship` | `stamina` | `hidden`, `shown` | `hidden` |
| `Fellowship` | `mana` | `hidden`, `shown` | `hidden` |
| `ActionBar` | `scroll` | `horizontal`, `vertical` | `horizontal` |
| `ActionBar` | `arrows` | `shown`, `hidden` | `shown` |
| `ActionBar` | `tabs` | `always`, `edit_hud` | `always` |
| `Inventory` | `icon_size` | `small`, `medium`, `large` | `medium` |
| `Magic` | `component_filter` | `all`, `carried`, `desired` | `all` |
| `Magic` | `component_sort` | `name`, `carried`, `desired` | `name` |
| `Experience` | `mode` | `auto`, `xp`, `luminance` | `auto` |
| `Radar` | `remote_arrow` | `hidden`, `shown` | `hidden` |

- **Reading is lenient, on purpose.** Every element option adds members, so a later build's option must never
  cost an older build the file: `options` is never a reason to reject a file. A member whose value is not a
  string, a value the element does not offer (compared ignoring case) and a member it does not know all read as
  that option's default and are kept and written back as read, in file order. An `options` that is not an object
  is kept like an unknown field and reads as no options. An empty object reads as absent and is not written back.
- **Writing.** A member's key is 1-32 of `[A-Za-z0-9_]` starting with a letter, its value 1-32 of
  `[A-Za-z0-9_-]`; the game writes values in lower case. Choosing an option's default removes its member, and
  `options` goes with its last member. Edits made by tooling (`ac_ui` without `persist`) last the session only.
- **Reset.** Edit HUD's Reset element and the toolbar's Reset remove `options` with the rest of the look;
  Reset HUD Layout (reset to game default) clears it with the entry.
- **The vitals' `layout`.** `stacked` is each vital's "Health  120 / 120" over its bar, 260 wide. `horizontal`
  puts the three side by side in one row, each its name over its numbers over its bar, as wide as its zone gives
  (426 units, or as wide as fits a column gap left of the notifications: 312.8 at 1280x720); a text too wide for
  its bar shrinks to fit. The player column under the vitals (the effects indicator, the pinned effects) moves up
  under the row. A skin that supplies its own vitals tree ignores it.
- **The vitals' `style`** (#2454). `standard` is the look above. `compact` drops the name row and centres each
  vital's numbers ("50/100") inside its bar, outlined so they read over any fill; each bar is as tall as its numbers
  and a unit above and below (22 units at Text Scale 1.0, 30 at 1.5), and numbers too wide for a narrow bar shrink to
  fit. The bars sit 2 units apart in a 2-unit rim of plate (#2465). It combines with `layout`: stacked, the column
  is 74 tall at Text Scale 1.0 (98 at 1.5) against Standard's 132; as the row, 26 (34). The player column under the vitals moves up with it. A skin that supplies its own vitals
  tree ignores it.
- **The fellowship's `stamina` and `mana`** (#2401). Each member's row always shows its health meter; `shown` adds
  that member's stamina, or mana, meter under it. Both are hidden by default (the user's call).
- **The spell bar's `scroll`** (#2528 S2). `horizontal` fills each column top to bottom and scrolls sideways;
  `vertical` fills each row left to right and scrolls up and down. See "Slot bars" above.
- **The spell bar's `arrows`** (#2536). `shown` shows the previous and next spell arrows, which select the spell
  before or after the selected one on the open tab and scroll it into view (wrapping, as retail's); `hidden` takes
  them away, and the bar is narrower by their room (its `size`, the slot area, is unchanged).
- **The spell bar's `tabs`** (#2655). `always` shows the tab strip (or the compact "< n >" stepper); `edit_hud` shows
  it only in Edit HUD, and outside it the header's room collapses, so the bar is its slots (and its spell arrows, which
  keep their own option). The tab keys still switch tabs. Each split window `ActionBar.<n>` has its own.
- **The Inventory's `icon_size`** (#7752). `small` (32), `medium` (48, the default, omitted when chosen) or `large` (64),
  set from the Inventory's settings menu and shared by the item-slot grids of the Inventory, the loot window
  (`ExternalContainer`), Salvage (`CraftingSalvage`), Trade (`Trade`) and Housing (`HousingContext`); pack columns and
  the paper doll stay fixed. Absent: `medium`, unless a character still carries a non-default size in legacy
  `Saved/Inventory/<scope>/presentation-v1.json` before a layout edit or reset. Follows the account default, Copy layout
  from, Save as account default and Reset HUD Layout; tooling (`ac_ui` / `ac_inventory icon_size`) lasts the session only.
- **The Magic window's `component_filter` and `component_sort`** (#7798). The Components tab's filter: `all` (every
  spell component, the default), `carried` (only those in the player's packs, as the Carried column counts them) or
  `desired` (only those with a desired amount over 0); and its order: `name` (the default), `carried` or `desired` (the
  most first, ties by name). Set by the tab's filter strip and sort dropdown; a window option, so it is not in Edit
  HUD's menu, but it travels with the character's entry like the others.

## Docked windows

ADR 0046 P3 docks the contextual windows (`Vendor`, `ExternalContainer`, `CraftingSalvage`,
`HousingContext`) beside the Inventory. Additive within version 1:

| Entry | Written when | Read as |
|---|---|---|
| `{"size": [w, h]}` | The player resizes the window while it is docked (or while it is not theirs), or drags it back in reach of the Inventory's edge -- within 40 layout units of it, overlapping it by a third of the narrower -- (which drops its `anchor` and `detached`). | Docked, at that size. |
| `{"detached": true, "anchor": [x, y], "size": [w, h]}` | The player drags the window by its title out of reach of the Inventory's edge (more than 40 layout units from it, or overlapping it by less than a third of the narrower). | Undocked, at `anchor`; the Inventory still opens for it. |
| `{"anchor": [x, y], ...}` without `detached` | Every entry written before docking. Nothing writes it now. | Docked: the anchor is kept and written back unchanged, but docking does not treat it as a placement. Where docking cannot place the window (no room), it opens there. |

The Inventory's own entry is unchanged: an `anchor` is the player's place, which docking never
moves or resizes. Nothing docking computes (a docked place, a size it narrows or shortens for the
session) is written. A reset (`inherits: false`, no entries) docks every contextual window.

## Chat tabs

ADR 0046 P3's Chat tabs, within version 1. Chat's strip shows the list and the player edits it
there: the strip's "+" button adds a tab or a window (#10035), a tab's right-click menu adds, renames, moves, filters,
pops out, returns and removes tabs,
a tab dragged out of a strip is its own window, and a tab dropped on any chat window's strip docks
there (P3-27c: every chat window is a group of tabs). Edits made by tooling (`ac_ui`) last the
session only and are never written. A fragment of `panels`:

```json
"Chat": {
  "anchor": [0.14, 0.86],
  "tabs": [
    {"id": "Main", "name": "Chat", "filters": ["chat"]},
    {"id": "Combat", "name": "Combat", "filters": ["combat"]},
    {"id": "t3f9a0c21", "name": "Tells", "filters": ["chat.tell"]},
    {"id": "t0b1c2d3e", "name": "Trade", "filters": ["chat.trade"], "window": "t3f9a0c21"}
  ]
},
"Chat.t3f9a0c21": {"detached": true, "anchor": [0.3, 0.7], "size": [430, 250]}
```

Here Tells is a window's main tab and Trade is docked to it: one window, `Chat.t3f9a0c21`, whose
strip shows Tells then Trade.

| Field | Type | Meaning |
|---|---|---|
| `panels.Chat.tabs` | array of 1-8 tab objects | The chat tabs, in strip order. Absent: the default tabs, `Main` and `Combat`, exactly as in the example. |
| `tabs[].id` | string, 1-24 of `[A-Za-z0-9_-]` starting with a letter | The tab's key, unique in the list ignoring case; `Chat.<id>` is its panel id. A tab the player adds gets `t` and 8 random hex digits that no tab or `Chat.<id>` entry in the character file or the account default already uses. |
| `tabs[].name` | string, 1-24 characters | The tab's label. |
| `tabs[].filters` | array of strings | What the tab shows (below). A repeated key counts once; an empty list shows nothing. Written back as read. |
| `tabs[].window` | string, optional | The id of the main tab of the window this tab is docked in (P3-27c). Absent: the tab is on the Chat window's strip, or is a window's main tab. |
| `tabs[].countUnread` | bool, optional | Whether the tab counts unread lines (#2621): its strip tab shows the count and the tell mark while another tab is on view. Written once the player chooses, from the tab's menu ("Show unread lines" / "Hide unread lines"), even when the choice matches the default. Absent: every tab counts but `Combat` (a tab players rarely watch would gather hundreds). A value that is not a bool is kept as an unknown field and reads as absent. Turned back on, a tab counts lines from then on. |
| `tabs[].timestamps` | bool, optional | Whether the tab shows each line's local arrival time before it (`5:06:07 `, Original View's form, muted; #7805). Set from the tab's menu ("Show timestamps" / "Hide timestamps"); written only while on. Absent or not a bool: off. Turned on, a tab stamps the lines that arrive from then on; centre-screen lines are never stamped. Separate from Options' Display Timestamps, which is Original View's. |
| `tabs[].floatingWindow` | whole number 1-4, optional | The Toggle Chat Window key (`ui.floating_chat.<n>`) that owns the window this tab is in (#10035). No two tabs share one: the first in the list keeps it. A tab keeps its number when it returns to the Chat window (its key pops it out again) and when any other tab goes. Absent: none; a window none of whose tabs has a number gives its main tab the lowest free one, in list order, as the list is read and after every edit (a fifth window has none). It is written with the next edit that changes the list, or at once where a later read would number the windows otherwise. Any other value is kept as an unknown field and reads as absent. |

A tab's other fields are kept and written back. Adding, removing, renaming, reordering,
refiltering or docking tabs changes the `Chat` entry, which copies on write like a move.

Every chat window is a group of tabs, and its first tab is its main tab. A tab with no `window`
whose `Chat.<id>` entry has `detached: true` is a window's main tab: that entry's `anchor` and
`size` place the window and resolve like any panel's, and the window keeps panel id `Chat.<id>`
for the tabs docked to it. A tab whose `window` names an earlier tab in the list that is a
window's main tab is docked to that window, in list order after it; the writer keeps a main tab
ahead of its docked tabs. A `window` that names no such tab (a later tab, a tab on the Chat
window, or no tab) reads as the Chat window, whatever the tab's own entry says; the next write
drops it. When a window's main tab leaves it (removed, returned, popped out, or moved along the
strip), the window passes to its next tab: that tab's `Chat.<id>` entry takes the old entry's
`anchor` and `size` with `detached: true`, the others' `window` names it, and the old main tab's
entry is written `detached: false` (or removed with the tab). A `Chat.<id>` entry whose id is
not in the list is ignored (and kept). Removing a tab removes its `Chat.<id>` entry from the
character file. The Chat window keeps a tab: a file with every tab off it shows its first tab
on it (with the tabs docked to that one).

Nothing is migrated. A `Chat` entry without `tabs` reads as the defaults, and `Chat.Combat`
is the `Combat` tab's entry, so a Combat tab already dragged out stays where it is.

A message shows in every tab whose filters select it. Keys match ignoring case. Keys are only
added, never renamed or reused; a key this build does not know is kept and selects nothing.

| Key | Selects |
|---|---|
| `chat` | Every `chat.` kind but `chat.magic` (in the `combat` group since #2656), including kinds a later build adds. |
| `chat.speech` | Local speech: the bridge's chat events without `AC_UI_CHAT_DIRECT`. |
| `chat.tell` | Tells: chat events with `AC_UI_CHAT_DIRECT` (tells to the character), and the game's lines of chat type 4 (the character's own sent tell, "You tell ...") and 0x1F (an admin tell). |
| `chat.system` | The lines the game itself shows (`AC_UI_EVENT_SYSTEM_TEXT`: refusals, notices and the server's system text) that no other key selects, including (#3943) a refused portal use the client prints as a magic line (chat type 7): "Non-player killers may not interact with that portal!", a quest (missing, or completed too long ago), level, PK, Olthoi, vitae, house-guest or expansion requirement, and the teleport and player-killer-battle timers. |
| `chat.magic` | The game's magic lines (retail's chat type 7, eTextTypeMagic) that the bridge did not already turn into a combat record, except the casts `combat.spells` selects: "You cast Heal Self and restore ...", resists, expiries, mana warnings, a portal link or recall; not a refused portal use, which is `chat.system` (#3943). In the `combat` group since #2656 (review 31): `combat` selects it and `chat` does not; the key keeps its name. |
| `chat.emote` | Emotes: chat type 0x0C, as a line or as a speech event. |
| `chat.spellcasting.mine` | The character's own spell words (#2676): chat type 0x11 whose speaker is the character, by object id, else (no id on the line) by name ignoring case. As a speech event, its sender; as a line, the speaker it names. |
| `chat.spellcasting.others` | Other casters' spell words and casting lines (#2676): chat type 0x11, as a line or as a speech event, whose speaker is not known to be the character (a line naming no speaker included). |
| `chat.spellcasting` | Both spell-word kinds: `chat.spellcasting.mine` and `chat.spellcasting.others`. The key spell words had before #2676 split them; still read with its meaning unchanged, never written: turning either kind on or off in a tab that names it writes the kinds still on in its place. |
| `chat.fellowship` | The fellowship channel (chat type 0x13), the character's own lines included. |
| `chat.allegiance` | The allegiance channel (chat type 0x12) and the allegiance room (0x21). |
| `chat.general` | The General room (chat type 0x1B). |
| `chat.trade` | The Trade room (chat type 0x1C). |
| `chat.lfg` | The LFG room (chat type 0x1D). |
| `chat.roleplay` | The Roleplay room (chat type 0x1E). |
| `chat.society` | The society rooms (chat type 0x20). |
| `chat.channel` | The other channels and their echoes: chat types 8 and 9 (for example the Audit channel), 0x0A and 0x0B (social channels) and 0x0E (the abuse channel). |
| `chat.appraisal` | Appraisal lines (chat type 0x10). |
| `chat.help` | Commands and help: command errors ("Unknown command: ...") and help (chat type 0x0F). |
| `combat` | Every `combat.` kind and `chat.magic`, including kinds a later build adds to the group. |
| `combat.outgoing` | The character's attacks: combat events with `AC_UI_COMBAT_OUTGOING`, and (protocol v109) the game's own combat lines of chat type 0x16. |
| `combat.incoming` | Attacks on the character: combat events without it, and (protocol v109) the game's own combat lines of chat types 0x15 and 0x06 (for example periodic and fall damage). |
| `combat.spells` | The character's casts on a target or itself (#2410): magic lines (chat type 7) that read `You cast <spell> on <target>` or `... on yourself`. Until #2410 they were `chat.magic`; a profile that picks `chat.magic` by key no longer shows them there. |
| `screen` | Center-screen messages: every line the game shows centre-screen (`AC_UI_SYSTEM_TEXT_SCREEN`, whatever its chat type; today chat type 0x1A), and Mattekar's own centre-screen lines. In no group: `chat` does not select it, so no tab shows it unless its filters name it. A line equal to the newest line already shown is not added again (the client prints some, such as "In Portal Space", several times). |
| `plugin.floating1` - `plugin.floating4` | A Decal plugin's line for retail's floating chat window 1-4 (Decal `AddChatText` targets 2-5): VTank's `/vt log` lines, or a category that Virindi Chat System routes to a floating window. Player chat it moves there (a tell, a fellowship or channel line) also keeps its own kind, as the Decal host reports the server's line uneaten. Retail shows such a line only in that window, never in the main chat, so these are in no group: no tab shows them unless its filters name them. A plugin's broadcast (target 0, which Original View's windows take by their text filters) and its line for the main window (target 1) stay `chat.system`. The line keeps its plugin's colour. |

A chat type the bridge starts publishing later shows under `chat.system` unless the same build
gives it a key of its own or an existing key it belongs to (protocol v108 gave the sent-tell and
admin-tell echoes `chat.tell`, and v109 gave the combat types 0x06, 0x15 and 0x16 the `combat.`
kinds); a type already under `chat.system` never moves out of it (chat
types 0, 5, 0x0D, 0x14, 0x17, 0x18 and 0x19 stay there). The one exception, at the user's
direction (review C9-2): a line retail shows centre-screen (the `AC_UI_SYSTEM_TEXT_SCREEN` flag)
is `screen`, whatever its type, so chat type 0x1A, which the bridge always flags, left
`chat.system`, and Mattekar's own centre-screen lines with it. A profile that picks
`chat.system` by key no longer shows them; add `screen` to show them. The
default tabs are `Main` (`["chat"]`, so it shows system lines, not magic lines or `screen`) and `Combat`
(`["combat"]`, which shows the character's casts, `combat.spells`, and every other magic line,
`chat.magic`).

#2676 (review 32) split spell words by speaker. Nothing is migrated: a saved `["chat"]` shows both
kinds, as it showed spell words, and a saved tab that names `chat.spellcasting` still selects both.
Chat Settings' colour for spell words (`[Mattekar.ChatColors] chat.spellcasting=`) loads as both kinds'
colour, a kind's own key winning, and the next save writes `chat.spellcasting.mine` and
`chat.spellcasting.others` in its place.

#2656 (review 31) moved `chat.magic` from the `chat` group to the `combat` group; nothing is
migrated and no key changed. A tab whose filters are a group key follows the group: a saved
`["chat"]` stops showing magic lines and a saved `["combat"]` starts. A tab whose filters name
`chat.magic` (as a tab with a chat kind unticked does, its group written out as its kinds) keeps
showing them, and a Combat tab narrowed to some combat kinds does not gain them. Ticking Magic on
a `["chat"]` tab writes `["chat", "chat.magic"]`.

`tabs` is a known field only on the `Chat` entry; on any other panel it is an unknown field,
kept as it is. In version 1 a malformed `tabs` on `Chat` rejects the file like any malformed
known field: not an array, empty or over 8 tabs, a tab that is not an object, a missing,
invalid or repeated id, a missing, empty or over-long name, `filters` that is missing or
not an array of strings, or a `window` that is not a string. An unknown filter key, and a
`window` naming no main tab, are not malformed. A file with a higher
`version` whose `tabs` this build cannot read keeps them unread (and unwritten, the file being
read-only) and shows the default tabs.

## Effect pins

#2190, within version 1: the effects the character pinned to the HUD from the Magic window's Effects
tab. The list lives on the `EffectPins` entry, so it follows the account default, Copy layout from and
Save as account default like any placement, and copies on write like a move. Reset HUD Layout (reset to
game default) clears it; Edit HUD's Reset element keeps it (see "HUD element look"). Edits made by
tooling (`ac_ui`, `ac.Magic.EffectPins pose`) last the session only. The Effects tab's Pin button (Pin to
HUD / Unpin from HUD) and the HUD row's Unpin edit it; the Magic domain follows it on every profile push.
While a pinned category's effect is on the character, the pin's `spell`, `name` and `icon` follow that
effect in memory (a recast at another level), and are written with the player's next pin edit.

```json
"EffectPins": {
  "pins": [
    {"category": 1, "spell": 1330, "name": "Strength Self IV", "icon": 100676147},
    {"category": 0, "spell": 42, "name": "", "icon": 0}
  ]
}
```

| Field | Type | Meaning |
|---|---|---|
| `panels.EffectPins.pins` | array of 0-8 pin objects | The pinned effects, in pin order. Absent or empty: nothing pinned. |
| `pins[].category` | integer, 0-4294967295, required | The effect's spell category: every level of a spell line shares it, so a pin keeps showing a recast at another level. 0: the pin is by spell. |
| `pins[].spell` | integer, 1-65535, required | The spell last pinned or seen in the category; the pin's key when `category` is 0. |
| `pins[].name` | string, 0-64 characters, optional | A display cache: the effect's name, shown while it is not on the character and the snapshot has no definition for it. Absent: empty. |
| `pins[].icon` | integer, 0-4294967295, optional | A display cache: the effect's icon id. Absent: 0 (none). |

A pin's key is its `category` when that is nonzero, else its `spell`; a category key and a spell key
never collide, whatever their numbers. This build always writes all four fields, and keeps any other
field on a pin, in file order.

`pins` is a known field only on the `EffectPins` entry; on any other panel it is an unknown field, kept
as it is. In version 1 a malformed `pins` rejects the file like any malformed known field (the store then
reads its `.lkg`): not an array, over 8 pins, a pin that is not an object, a missing or non-integer
`category` or `spell`, a value out of its range, a `name` that is not a string or is over 64 characters,
a non-integer `icon`, or two pins with one key. A file with a higher `version` whose `pins` this build
cannot read keeps them unread (and unwritten, the file being read-only) and shows nothing pinned.

## Spellbook filters

Within version 1: the Magic window's Spellbook school and level check boxes the character cleared, on the `Magic`
entry, so they stay set across sessions and follow the account default, Copy layout from and Save as account default
like any placement, copying on write like a move. Reset HUD Layout (reset to game default) clears them; Edit HUD's
Reset element keeps them. The search is never saved. A check box click and "Clear search and filters" write it;
tooling (`ac_ui`) edits last the session only. The Magic domain follows it on every profile push.

```json
"Magic": {"anchor": [0.62, 0.1], "spellFilters": {"hiddenSchools": [3], "hiddenLevels": [1, 2], "target": "self"}}
```

| Field | Type | Meaning |
|---|---|---|
| `spellFilters` | object, optional | The Spellbook's saved filters. Absent: every school, level, and target shown; the game removes the field when nothing is filtered. |
| `spellFilters.hiddenSchools` | array of integers 1-255, optional | The schools hidden: 1 War, 2 Life, 3 Item, 4 Creature, 5 Void. Absent: none. |
| `spellFilters.hiddenLevels` | array of integers 1-255, optional | The spell levels hidden, 1-8 (I-VIII). Absent: none. |
| `spellFilters.target` | string, optional | The Spellbook's target filter: `"self"`, `"other"`, or `"combat_utility"`. Absent: all spells shown. Always stored in the layout profile (never sent to the server, even in native casting). |

Read leniently, as `spellBarMode` is: a `spellFilters` that is not an object reads as every school, level, and target shown,
and a list that is not an array of integers 1-255 as hiding nothing (the other fields still count), and an unknown or
non-string `target` as all spells shown; either is kept
and written back exactly as read until the player changes that filter, which rewrites that field. A value with no
check box (a school this build does not list) is ignored, and kept when the player changes the check boxes; so are
the object's other fields. A change that leaves the filters as held writes nothing (an inherited entry stays
inherited). On any other entry it is an unknown field, kept as it is.

## Spell bar mode and tabs

#2590, within version 1: the spell bar's mode and, for Split mode, how the eight retail spell tabs are arranged
into windows. Both live on the `ActionBar` entry, so they are per character: they follow the account default,
Copy layout from and Save as account default like any placement, and copy on write like a move. Reset HUD Layout
(reset to game default) clears them with the entry; Edit HUD's Reset element and the toolbar's Reset keep them
(they are not the element's place or look). Each split window is the panel `ActionBar.<n>`, n its main tab (1-8),
whose entry takes `detached`, `anchor`, `size` and `options` as any panel's do.

```json
"ActionBar": {
  "anchor": [0.5, 0.92],
  "spellBarMode": "split",
  "spellTabs": [
    {"tab": 1, "cells": [1330, 0, 42]},
    {"tab": 2},
    {"tab": 4},
    {"tab": 3, "window": 4},
    {"tab": 5}, {"tab": 6}, {"tab": 7}, {"tab": 8}
  ]
},
"ActionBar.4": {"detached": true, "anchor": [0.3, 0.7], "size": [324, 108]}
```

Here tab 4 is a window's main tab and tab 3 is docked to it: one window, `ActionBar.4`, whose strip shows 4 then 3.
The spell bar itself shows the other six.

| Field | Type | Meaning |
|---|---|---|
| `spellBarMode` | string | `split`: Split mode. Absent, or any other value: Single, the spell bar as it always was. Compared ignoring case; the game writes `split` and removes the field for Single. |
| `spellTabs` | array of 1-8 tab objects | The spell tabs, in strip order. Absent: the default, every tab on the spell bar in retail's order. |
| `spellTabs[].tab` | integer, 1-8, unique in the list | The retail favorites tab. |
| `spellTabs[].window` | integer, 1-8, optional | The main tab of the split window this tab is docked in. Absent: the tab is on the spell bar, or is a window's main tab. |
| `spellTabs[].cells` | array of at most 4096 integers 0-65535, optional | The tab's slots in fill order: a spell id, or 0 for a gap the player left. Read with its gaps skipped it is the server's order for the tab. Absent: no gaps saved. |

A tab's other fields are kept and written back. The windows resolve as Chat's do: a tab with no `window` whose
`ActionBar.<tab>` entry has `detached: true` is a window's main tab; a tab whose `window` names an earlier tab in
the list that is a window's main tab is docked to that window, in list order after it; a `window` naming no such
tab reads as the spell bar. A tab missing from the list is on the spell bar, after the listed ones, in retail's
order.

- **Per character.** The mode is the character's, never a machine setting: Settings > Interface > HUD Layout's
  Spell Bar Mode writes it at once (it is not part of Apply). Switching to Split asks first, in the row:
  "Split mode lets you drag spell tabs into their own windows. There can be at most 8 tabs, and the original
  client's spell bar will no longer match this layout." ("Use Split" / "Keep Single"); a no leaves Single.
  Switching back to Single asks nothing and keeps `spellTabs` and the `ActionBar.<n>` entries, unused, for the
  next Split. Tooling (`ac_ui`) reaches the presses that write it only with `allow_destructive`, as the
  layout actions; hold `ac_ui profile op=readonly` around a check.
- **Reading is lenient, on purpose**, as element options are and unlike Chat's `tabs`: neither field is ever a
  reason to reject a file. A `spellBarMode` that is not a string reads as Single; a malformed `spellTabs` (not an
  array, empty or over 8 tabs, a tab that is not an object, a missing, out-of-range or repeated `tab`, a `window`
  that is not an integer 1-8, `cells` that is not an array of integers 0-65535 or holds over 4096) reads as the
  default arrangement. Either is kept and written back exactly as read. On any other entry both are unknown
  fields, kept as they are.
- **The windows** (#2590 PR3) are HUD elements, in Edit HUD in Split mode only, and show only in magic stance. A tab
  dragged off any strip (or its menu's "Move to new window", the compact "< n >" header's way out: a right press on
  its number) becomes the window `ActionBar.<tab>`, recorded `detached` with its place; a tab dropped on a window's
  strip docks there; a window dragged by its first tab moves, and dropped on another strip merges there (its entry
  recorded not detached). The spell bar keeps at least one tab, and its own first tab drags alone (the bar is placed
  in Edit HUD, never by a tab). Every change writes the whole `spellTabs` list (`cells` and unknown fields kept);
  tooling's (`ac_ui`) edits last the session only. Each window shows one of its tabs, chosen there (session only):
  retail's open tab is the cursor a cast or edit acts on, opened first when another (the tab switch, then the cast or
  edit; nothing is sent if the open tab moves meanwhile). A spell moved between two windows' tabs is one request
  (v133 PLACE_IN_TAB, #2590 PR4). Each window keeps its own `size` and `options`.
- **Gaps** (#2590 PR5) exist in Split mode only; Single mode's bar is retail's order, dense, and leaves `cells` as
  they are for the next Split. A tab's `cells` is written only while it has a gap before its last spell (a tab
  without one is the server's order: the field goes). The server owns the order, and the cells follow it: whenever
  a tab's order changes, here or elsewhere, and at login, the cells are merged with it, moving as little as they
  can: the longest run of their spells already in the server's order keeps its cells; a spell no longer on the tab
  leaves a gap; a spell the server moved within the tab leaves its cell (it closes) and, as a new spell does, takes
  the gap right after its predecessor's cell (the first cell for the first spell), or a new cell there. Cells from
  another character (Copy Layout) or stale ones reconcile the same way. A spell dropped into a gap (or a well past
  the last spell) takes that cell, its old cell becoming a gap (a spell dragged off a window, or to another tab,
  leaves a gap too); one dropped on a spell's edge is inserted there as before. A drop that keeps the server's
  order (a slide into a gap) changes the cells alone; one that changes it sends one PLACE_IN_TAB (out of its source
  tab for another window's spell) and its cells are kept only when it answers APPLIED. Trailing gaps are not kept
  (the grid's wells show that room).

## Character names

A character file names its character in the top-level `character` field, so another character of the
same account can offer it by name in Settings > Interface > Copy Layout From (never by its hex id).

- **When it is written.** Once the character is in the world and its name is known (the character list
  or a selection names it, else the bridge's name query for the player's own object, #2199), a character
  file that lacks it or names it otherwise is changed like a placement (debounced, held by an Edit HUD
  session, not written read-only). A character with no file of its own (it follows the account default)
  gets no file for its name: there is nothing to copy from it. Reset and Copy write the name of the
  character the file belongs to, never a copy source's.
- **`default.json`** carries no `character`; Save as account default leaves it out.
- **Reading.** In version 1 a `character` that is not a string of 1-64 characters makes the file
  malformed (rejected, as any malformed known field); a newer version's is left out. An older file
  without it reads as unnamed.
- **Listing** (`FAcLayoutProfileStore::ListCharacterProfiles`): the account's `<GID>.json` files other
  than the active character's that read as profiles (no `.lkg` recovery) and have a name, sorted by
  name; of two files with one name (a character deleted and made again), the newer. An unnamed or
  malformed file is not offered.
- **Other accounts** (#8052, `ListOtherAccountProfiles`): the same listing for every other account
  directory on the machine. Settings shows each as "<character> (<account>)", the account named as
  the lobby names its saved account (its alias, else its user name, with " on <server>" when more
  than one server is saved; the token is matched by deriving each saved account's scope). An account
  the lobby does not know reads "another account". The token is never shown or logged.

## Resolution

For each panel: the character's own entry; else, if the character file is missing or has
`inherits: true`, the account default's entry; else the game default. A character follows the
account default per panel until it moves that panel: the first move copies the entry it was
following (its look and unknown fields included) into the character file and changes only what
moved. A new account default therefore reaches every character's unmoved panels and never
overwrites a panel a character moved.

| Action | Effect |
|---|---|
| Reset to game default (Settings "Reset HUD Layout", `ac.Ui profile reset`, `ac.HudLayoutReset`) | The character file becomes `{"inherits": false, "panels": {}}` (with its `character` name). |
| Revert to account default (Settings "Revert to Account Default", `ac.Ui profile revert`) | The character file and its `.lkg` are deleted. |
| Save as account default (Settings "Save as Account Default", `ac.Ui profile save_default`) | `default.json` becomes the character's resolved layout, keeping its unknown top-level fields. The character file is unchanged. Refused while `default.json` is a newer version. |
| Copy from another character (Settings "Copy Layout From", by name; `ac.Ui profile copy <gid>`) | The character file becomes a copy of that character's file, named for this character. From another account (#8052, Settings only), the panels the source followed from its own account default are copied in too and `inherits` becomes false, so the copy resolves exactly as the source did. The source's files are never changed. |
| Use for new accounts (Settings "Use for New Accounts", #8052) | `Saved/Mattekar/Layout/new_account_default.json` becomes the character's resolved layout (as Save as account default builds it). |
| Clear the new-account layout (Settings "Clear New Account Layout") | That file and its `.lkg` are deleted. |

The actions work only in-world; out of world they are refused with "Enter the world to reset
this character's layout." (or "...to change..."). The player's controls are Settings > Interface's
"HUD Layout" rows (ADR 0046 P5-4): Edit HUD, then the actions, each asking first in its row
(the kit's inline confirmation; its yes runs it, its no or Escape keeps the layout) and
running through `UAcUiWindowManager::RunLayoutProfileAction`. Out of world each is off with that
refusal; Revert is off while the character has no layout of its own, Save while `default.json` is a
newer version, Copy while no other character on the machine has a named layout, and Clear New
Account Layout while none is set (that one is not listed in the rows' note). Edit
HUD's own Reset (P5-1) is not this action: inside the session it clears `anchor`, `size`, `visible`, `scale`, `opacity` and `options` from
each HUD element's character entry (copy-on-write, keeping chat tabs, effect pins, `detached` and unknown
fields), leaves windows alone, and is written by Done or undone by Cancel. It keeps the spell bar's `spellBarMode` and `spellTabs`
(#2590) as it keeps chat tabs.

## Validation

A file is rejected when it is over 256 KiB, is not a JSON object, has another `schema`, has no
integer `version` >= 1, has more than 256 panels, or (in version 1) has a panel id that is not
1-64 of `[A-Za-z0-9_.-]` starting with a letter, a panel entry that is not an object, any
malformed or non-finite known field, or a non-finite number in a panel entry. A rejected file is replaced in memory by its `.lkg`; with no
usable `.lkg` the file counts as absent (and the next change rewrites it).

A file with a higher `version` loads leniently (an invalid panel id or a malformed entry is
skipped) and read-only: moves apply in memory for the session and are never written, so a newer
build's file is not clobbered. An explicit reset or copy replaces the character file; save as
default is refused while `default.json` is a newer version, since every character on the account
follows it.

The writer enforces the same caps. Over a cap it first drops the entries of ids that are
neither registered panels nor presented this session (logged); if the document is still over,
nothing is written. It never emits a file the reader would reject.

## Timing

- The profile activates synchronously on the first in-world frame with a nonzero character GID,
  and on every GID change: the previous character's pending change is written to its own file
  first, then the new profile loads, the generation is bumped and every presented panel (open or
  closed) is given its placement before it next paints.
- Moves are written at most once a second, to the file of the character they were made under,
  and flushed at once on a GID change, on leaving the world, on bridge loss and at shutdown. A
  debounced write that fails (something holding the file) is retried 1, 2, 4, 8 and 16 seconds
  later, then given up with a log line; a flush on the way out of the profile tries once.
- **Edit HUD sessions** (ADR 0046 P5): entering Edit HUD writes a change still waiting for its
  debounce (it is the player's), then snapshots the character's document and holds every later
  change in memory. Done writes the session's changes once. Cancel puts the document back exactly
  (`inherits`, unknown fields and the pending state) and writes nothing; the generation does not
  move, and the panels are pushed again. A GID change, leaving the world, bridge loss and a profile
  action (reset, revert, copy, save as default) end the session keeping its changes (the user's
  Q7(a) on #2304). A read-only scope opens a session too and still writes nothing.
- Leaving the world (character select) or losing the bridge flushes and then deactivates the
  profile; entering the world again, even as the same character, activates it and pushes every
  panel. Deactivation itself places no panel.
- `ac_ui state` reports `profile{active, source, gid, generation, writable, account}` and each
  panel's `layout_source` (`character`, `account` or `game`); `ac.Ui profile status` also lists
  every registered panel's resolved entry.

## Migration from `[Mattekar.HudLayout]`

The machine-wide `[Mattekar.HudLayout]` section of `MattekarUser.ini` (HUD layout V2) is
converted once, one way, at settings load: `V2.<Id>.Anchor`, `V2.<Id>.Size` and
`V2.Chat.Combat.Detached` become the v1 seed at `Saved/Mattekar/Layout/legacy_hud_layout.json`,
and the section is emptied. HUD layout V1 `<Id>.Position` keys are dropped with a log line. If
the seed already exists, a rerun only empties the section. On each account's first activation
once the seed exists, `default.json` is written from the seed (unless it exists) and the
`legacy_seed.done` marker is written; seeding never repeats once the marker exists, even if
`default.json` is deleted later. The marker is written only when a seed was considered: an
account activated while there is no seed (a fresh install, or a seed that could not be written
yet) and no `default.json` gets no marker, so a seed written by a later launch still reaches it.

The machine's layout for new accounts (#8052) is seeded the same way and comes first: an account
activated for the first time on this machine (nothing of it saved yet under
`Saved/Mattekar/Accounts/<token>/`) gets `default.json` from `new_account_default.json` when it
exists, then the marker. Every activation makes the account's `Layout/` directory, so an account
played before never takes it, whether or not it saved a layout, and a later change to it never
reaches an account already seeded.
