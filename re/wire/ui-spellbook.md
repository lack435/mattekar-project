# UI spellbook

How the 2015 client's spellbook works: the panels window's page `SpellManagementPanel_Field` (`0x10000190`, panel id
13; [ui-panels.md](ui-panels.md), "The panels window"), which the toolbar's Magic button opens. Learned spells and
their wire messages are in [player-state-actions.md](player-state-actions.md) and
[magic-combat-events.md](magic-combat-events.md); spell icons are composed as in
[ui-combat-panel.md](ui-combat-panel.md); the spell bar's favorites are in
[re/offsets/action-bar.md](../offsets/action-bar.md). VAs are from the disassembly.

## The page

The page's base is `RootSpellManagement_Field` (`0x100002A8` in layout `0x21000034`): a tab panel (type 8,
[ui-panels.md](ui-panels.md), "Tab panels").

| Element | What |
|---|---|
| `0x100002A9` | the Spellbook tab, (0, 0) 138 x 25 |
| `0x100002AA` | the Components tab, (138, 0) 138 x 25 |
| `0x100002AB` | the close button, (276, 0) 24 x 25 |
| `0x100002AC` | the spellbook page (`gmSpellbookUI`, base `0x10000294` in `0x21000032`), at (0, 25) |
| `0x100002AD` | the components page (`gmSpellComponentUI`, base `0x100002A7` in `0x21000033`), at (0, 25) |

The tabs' template (`0x1000043A` in `0x2100004D`) has state `0x0B` closed and `0x0C` open.

## The spellbook page

| Element | What |
|---|---|
| `0x10000295` | the spell list: an item list of one column, 280 x 224, scrollbar `0x10000296`; each row is `ItemSlot_SpellbookEntry` (`0x10000343` in `0x21000037`), 280 x 32: the icon `0x1000033B`, the selection overlay `0x10000342` (image `0x06001397`) and the name `0x10000344` at (42, 0), truncated |
| `0x10000297` | the filter box, (0, 224) 300 x 113: "Schools:" and "Levels:" |
| `0x10000298`, `0x10000299`, `0x1000029A`, `0x1000029B`, `0x100005C0` | the Creature, Item, Life, War and Void check boxes |
| `0x1000029C` .. `0x100002A2`, `0x1000054E` | the level I to VIII check boxes |
| `0x100002A5` | the Delete button |

The check boxes are `SmallRoundCheckBox` (`0x10000329` in `0x21000044`): state 6 checked, 1 not.

**The list** (`UpdateFromPlayerDesc`, `0x48BDD0`, on the player description and a removed spell):
- Every learned spell, in ascending display order (`CSpellBase` display order): `GetSortedInsertionPlace` (`0x48B720`)
  inserts each before the first row with a larger one, so ties keep their order.
- A spell shows only when the filter mask (`PlayerModule +0x94`) has its school's bit and its level's bit
  (`IsFilteredOut`, `0x48B190`):

  | Bit | Shows |
  |---|---|
  | `0x1`, `0x2`, `0x4`, `0x8`, `0x2000` | Creature, Item, Life, War, Void (schools 4, 3, 2, 1, 5) |
  | `0x10` .. `0x800` | levels I to VIII (by the spell's level heuristic) |
  | `0x1000` | level IX (no check box) |

- Each check box takes state 6 when its bit is set (`ResetFilterButtons`, `0x48B270`).

**Input** (`ListenToElementMessage`, `0x48C2B0`):
- **A press on a row** selects it (`SetSelected`, `0x48B820`): the overlay moves to it and the list scrolls to it.
- **A double-click** adds the spell to the open spell bar tab (`AddSpellShortcut`, appended unless it is already there).
- **A drag** from a spell row carries its 32 x 32 icon at the pointer. Dropping on an occupied favorite slot inserts
  before it. Releasing a spellbook drag outside the bar does not edit the favorites or forget the spell. A stock
  UI check inserted Armor Other I before the first favorite, then released the same spellbook drag over the world
  with its favorite unchanged.
    In Original View, if a list update changes the pressed row before the drag starts, the gesture is cancelled.
- **A check box** sets or clears its bit; a changed mask is stored and sent (`SpellbookFilterEvent`, `0x0286`), and the
  list is rebuilt from the top (`UpdateFilter`, `0x48B8C0`).
- **Delete** (`DeleteSpell`, `0x48C030`), with a spell selected, asks "Are you sure you want to remove %s from your
  spellbook? You will no longer be able to cast this spell unless you learn it again!"; yes sends `RemoveSpell`
  (`0x01A8`). Without a selection it does nothing; it is never ghosted.

## The components page

`gmSpellComponentUI`: a list box (`0x10000464`) of the spell components the player carries, under a header per
category (template `0x10000466`), each row (`0x10000467`) its icon, name, count and an editable buy-to level
(`0x1000046B`, 0 to 5000, sent as `SetDesiredComponentLevel`). A press on a component selects the first one carried.

The component table (`0x0E00000F`) supplies names, icons and categories.
The component class map (`0x27000002`) relates those ids to the inventory's
weenie classes. The stock row's icon is a UIItem bound to the first
carried instance (0x48A250), with the row's own background visible around
the icon. The stock page creates a header for a category with carried
components. At 0x48ACB5 it puts the category on the header and looks up its
text in table enum `0x10000001`. The category indices 0 through 6 reference
rows `0x010D2D73`, `0x0A965D33`, `0x0AA95313`, `0x0429F2BC`, `0x08A4D6A3`,
`0x0E213633` and `0x0AAEE2D3` in that order. Row quantities reflect the
carried stack totals. Within a category the retail component inventory
inserts by the carried item's name (case-sensitive, 0x5878D0), which the
row displays. The row stores its purchasable weenie class under
`0x1000004C`. Copper Scarab uses class 686 for buy-to levels and formula
component 3 for the component table lookup.

## How Original View hosts it

`UAcRetailSpellbookDomain` draws the page from the player's DATs and the Magic model's learned spells:
- **Opening:** the Magic window's open, close and toggle reach the page while the host shows retail's UI
  (`UAcMagicDomain`); each view keeps its own open state. The page stands in the panels window
  (`UAcRetailUiDomain::HostPanelPage`), fitted to its page container as the panels window fits its pages (the page's
  own layout is 300 x 600).
- **The list:** each row's name is drawn by the slot template's name element (`0x10000344`). The filter word comes
  from the native session or the retail player's live module, with the login PlayerDescription as a fallback.
  Selecting a shown spell reveals its row. A changed filter word resets the scroll once after the rows rebuild.
- **Input:** a press selects; a double-click places the spell at the end of the open spell bar tab. Dragging a learned
  spell row uses the retail host's pointer icon and drops onto the favorite strip. Only a drag that started on the
  strip can remove a favorite when released outside it. The tabs switch pages and the close button closes the page.

The v185 retail bridge extension copies the live filter and desired
component table under its own seqlock. Retail filter, confirmed Delete and
desired-level edits travel through one sequenced mailbox stamped with the
player and bridge identity. Each filter edit carries a single bit and its
desired state, leaving the other bits as the live client has them. The
dispatch reply reports the local operation; removal follows the server's
learned-spell update.

The Components list uses row templates from layout `0x21000033`: composed item icon
`0x10000468`, name `0x10000469`, carried count `0x1000046A`, and buy-to
field `0x1000046B`. Pressing the buy-to field gives its retail surface
keyboard ownership while typing. The game and Decal's hotkey mirror do not
receive these keys. Enter or completing the edit submits a valid level.
Escape, closing the page or losing the edited component cancels the draft
and gives the keyboard back.
Opening the row with an invalid live buy-to level displays zero and requests
the stock correction once. The retail mailbox checks the observed invalid
level with the live getter (0x5D5850) before sending zero. The native session
checks the current stored range before it sends zero. A newer valid edit
supersedes an outstanding correction.

## The F5 and F6 keys

The factory keymap's UICommands section (input map `0x10000009`) binds F5 to `ToggleSpellbookPanel` (action
`0x10000011`) and F6 to `ToggleSpellComponentsPanel` (action `0x10000012`), both with activation 3 (press and
release). Both keys reach this page's tab panel; neither opens a separate window. Stock, dispatched live through
`CInputManager::SendActionToListeners` (`0x431440`) and captured from the frame:
- F6 with the page closed opens it on the Components tab. F6 again closes it.
- F5 opens the page on the Spellbook tab. F6 then switches it to Components; the page stays open.
- F5 with the page open on Components switches it to the Spellbook tab. F5 again closes it.

So each key opens the page on its own tab, switches to that tab when the page shows the other, and closes the page
only when its own tab is showing. Native Original View runs `ui.magic` and `ui.spell_components` this way on the
hosted page (`UAcMagicDomain`).
