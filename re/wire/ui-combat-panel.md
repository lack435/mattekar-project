# UI combat panel and power bar

How the 2015 client shows its spellcasting and combat bars and the power bar. The bars are the two pages of one
floating window, the combat panel; the power bar is a floating window of its own. Spell favorites, their edits and
the endowment are in [re/offsets/action-bar.md](../offsets/action-bar.md); the combat state the bar shows is in
[re/offsets/combat-bar.md](../offsets/combat-bar.md); casting is in [re/offsets/magic-cast.md](../offsets/magic-cast.md).
Element trees, item lists and scrollbars are in [ui-panels.md](ui-panels.md) and [ui-items.md](ui-items.md); the
one-page-at-a-time rule is the environment panel's ([ui-env-panel.md](ui-env-panel.md)). VAs are from the disassembly.

## The combat panel

`gmFloatyCombatPanelUI` (element type `0x10000054`), layout `0x21000073` (`classic_floatycombatpanel`), root
`0x100006A4`, 610 x 90. The gameplay layout places it as `0x100006B5` (tag `COMB`, window id `0x0F`) at (0, 400).

- **Limits:** width 410 to 3000, height 70 to 90.
- **Pages,** each at (5, 5) 600 x 80:
  - `0x1000005C` `CombatPanel`, panel id 17: the combat bar (`gmCombatUI`);
  - `0x10000061` `Spellcasting`, panel id 22: the spellcasting bar (`gmSpellcastingUI`).
- **Frame:** the `_Locked` pieces `0x100006A5` to `0x100006AC`. Unlocked, the top border `0x100006AE` drags (type 2);
  the corners and the left, right and bottom borders resize (type 9). The environment panel's bottom border drags
  instead.

`PostInit` (`0x4D5D30`) listens for the panel visibility, combat mode and player description notices.

**One page at a time.** The base class is the environment panel's (`gmCombatPanelUI`), with the same
`RecvNotice_SetPanelVisibility` (`0x4F6560`): a page that shows hides the page before and shows the window; the page
showing that hides takes the window with it.

**By combat mode,** each page shows or hides itself:
- **Peace:** both hide, so the window hides.
- **Melee and missile:** the combat page shows (`gmCombatUI::RecvNotice_SetCombatMode`, `0x4CD210`), unless the
  AdvancedCombatUI option is on (`PlayerModule::AdvancedCombatUI`, `0x5D3E40`): then the combat page hides in every
  mode and the power bar carries the attack.
- **Magic:** the spell page shows (`gmSpellcastingUI::RecvNotice_SetCombatMode`, `0x4C7E70`), then refreshes the
  endowment icon and the Cast button.

## The spellcasting bar

Layout `0x21000010` (`classic_spellcasting`), root `0x1000009F`, 800 x 80.

| Element | What |
|---|---|
| `0x100000A0` | the background, image `0x06004CC2` |
| `0x1000048B` | the spell name, at (40, 40) 450 x 18 in the background |
| `0x100000A2` | the tab panel (type 8) |
| `0x100000A3` .. `0x100000A9`, `0x100005C2` | tabs I to VIII, 47 x 20 each along the top; state `0x0C` open (`0x06005EB8`), `0x0B` closed (`0x06005EB9`) |
| `0x100000AA` .. `0x100000B0`, `0x100005C3` | banks 1 to 8, all at (40, 22) 685 x 36 |
| `0x100000B5` / `0x100000B6` | each bank's horizontal scrollbar and spell list (the bank template's; every bank has the same ids): one row of 32-pixel places, slot `0x10000341` |
| `0x100000B1` | the endowment icon at (4, 24): underlay `0x10000452`, overlay `0x10000453`, selected mark `0x10000454` |
| `0x100000B2` | the Cast button, at (725, 24) 75 x 32 |

**Tabs.** `PostInit` (`0x4C68F0`) pairs each tab with its bank's list (`SpellCastSubMenu::Init`, `0x4C6680`). A click
opens the tab (`UIElement_Panel::OpenTab`, `0x46C110`): its bank shows, the tab goes to `0x0C` and the others to
`0x0B`. The bar then refreshes the endowment, the Cast button and the shortcut numbers.

**Favorites.** Each tab shows its spells in order, with no display cap. On first opening the spellcasting page
after login with saved favorites on tab I, the first nine favorites have number badges. Empty places use the
plain brown slot background. Changing tabs or editing the open tab refreshes the shortcut overlays
(`0x4C67D0`), numbering the first nine places, including empty places. An empty numbered place is a blue square.
In a stock control with three saved favorites, the brown places followed badges 1-3 after login. Switching to
an empty tab showed blue numbers, and switching back showed blue squares following the same three favorites.
The ninth place is the last one that can show a number in either state. Each favorite's tooltip is its name
and "Double-click to cast this spell".

**Icons** (`ClientMagicSystem::CompositeSpellIcon`, `0x5682F0`), composed into the 32 x 32 icon:
1. the backdrop for the spell formula's power level (enum map category `0x10000006`), copied;
2. the spell's icon, blended over it (4Alpha);
3. every opaque white pixel replaced by the same pixel of the border colour: category `0x10000007` value 1 for a
   reversed spell (bitfield `0x10`), else 2;
4. the corner mark, blended: value 4 for a fellowship spell (`0x2000`), else 3 for a self-targeted one (`0x8`), else
   none.

The spellbook, spell bar, and examination page use this same formula tier for the backdrop. A typical level VII spell
uses tier 8 and level VIII uses tier 10. The spellbook filter uses the spell's displayed level. The bridge publishes both
values in the magic snapshot, and the native backend uses `AcCore::GetSpellScarabLevel` for the formula tier.

**Input** (`ListenToElementMessage`, `0x4C86A0`):
- A press on a favorite selects it (`SpellCastSubMenu::SetSelected`, `0x4C66F0`): the selected state moves to it, the
  list scrolls it into view, and the tab's endowment selection clears.
- A double-click casts it (`Cast`, `0x4C6C40`).
- A drag from the open tab's favorites carries that spell. Dropping on an occupied place inserts before it;
  dropping on an empty place or the strip background appends. The target is an index in the original list,
  so the move adjusts it if the lifted spell was earlier in the list. An unclaimed release outside the panel
  removes the spell from that tab. Escape cancels the edit. See [Editing favorites](../offsets/action-bar.md#editing-favorites).
- The endowment icon: a press selects the endowment, a double-click casts it, the examine press examines the caster.
- The Cast button casts the open tab's selection.

**Cast** (`0x4C6C40`): the endowment through the caster's use (`ItemHolder::UseObject(item, 1, 1)`); no selection:
"You must select a spell to cast"; else `ClientMagicSystem::CastSpell(spell, true)` (`0x568DE0`).

**The Cast button and the name** (`UpdateCastButtonTooltip`, `0x4C7620`). The button starts ghosted (state `0x0D`)
and goes to 1 only when a cast can go now:
- **Nothing selected:** "You have no spells ready to cast" (no favorites and no endowment) or "Select a spell to
  cast".
- **A spell:**
  - The name shows.
  - Untargeted (its formula has no targeting type) or self-targeted (bitfield `0x8`): "CAST %s", enabled.
  - With no object selected: "You must select a target for %s".
  - With a selected object the spell can take (`ObjectCompatibleWithSpell`, `0x5689D0`): "CAST %s on %s", enabled.
  - Otherwise: "You must select an appropriate target for %s".
- **The endowment:** "item (spell)" as the name, and "USE the ..." texts the same way, by the caster's useability.

**What the spell can take** (`ObjectCompatibleWithSpellTargetType`, `0x567FD0`, with the spell's target type):
- Type 0 takes only no object; another type needs one.
- Yourself only when the type has a bit of `0x8107`.
- Never a stack of more than one.
- The object's type must share a bit with the target type, or the type must have a bit of `0x8107`. The object
  must be a player (descriptor bit `0x08`) or attackable (bit `0x10`), and have no pet owner.

The selection changing (`0x4C7E60`) runs the check again.

## The combat bar

Layout `0x21000007` (`classic_combat`), root `0x1000004B`, 800 x 80, states `0x10000003` melee and `0x10000004`
missile.

| Element | What |
|---|---|
| `0x1000004F` | the power slider (a type 11 bar, 707 x 14; its thumb is child 1, 12 x 14) |
| `0x10000050` | the power meter in the slider, fill image `0x06001200` |
| `0x100005EF` | the recklessness band, x 70 to 637 |
| `0x10000051`, `0x10000052` | "Speed" and, by state, "Power" (melee) or "Accuracy" (missile) |
| `0x10000053` .. `0x10000055` | the AutoRepeatAttack, AutoTarget and "Target In View" check boxes |
| `0x10000056` | the attack button group (default Medium) |
| `0x10000057` / `0x10000058` / `0x10000059` | High, Medium, Low, 72 x 19 each; template `0x1000005A` states 1, 3, 6, 8 |

- **Options** (`gmCombatUI::PostInit`, `0x4CCD90`): the three layout elements inherit checkbox type
  `0x10000035` from template `0x21000044/0x1000032B`. The text and click belong to each resolved element.
  Each button's state (1 off, 6 on, 3 and 8 pressed, 0x0D ghosted) passes to its dot child `0x10000328`.
  The labels and help in string-table enum `0x10000003` use the stems `AutoRepeatAttack`, `AutoTarget`,
  and `ViewCombatTarget`, paired with PlayerOption IDs 0, 13, and 7.
  A click applies through the player option setter. ID 0 sends immediately while IDs 13 and 7 mark the
  module dirty for its normal save, as in [player-state-actions.md](player-state-actions.md#character-options).
- **Combat mode** (`0x4CD210`): melee takes `0x10000003` and shows the band when Recklessness (skill `0x32`) is
  trained or specialized; missile takes `0x10000004`; any other mode hides.
- **Attack buttons** (`0x4CD020`): a press asks for its height and starts building (`SetRequestedAttackHeight`,
  `0x56D640`); the release lets the attack go (`EndAttackRequest`, `0x56CE30`).
- **Slider:** its value is the power asked for (`ClientCombatSystem +0x4C`, clamped to 0..1).
- **Notices:** the attack height selects its button in the group (`0x4CCC70`); the combat power bar's level fills the
  meter (`0x4CCCD0`); the asked power moves the slider (`0x4CCD00`).

## The power bar

`gmPowerbarUI` (`0x1000000F`) in its floating window (type `0x10000053`), layout `0x21000072`
(`classic_floatypowerbar`), root `0x10000612`, 610 x 25, placed as `0x10000613` (tag `PBAR`, window id `0x0D`) at
(95, 400). Width 50 to 810, height 25.

- **Elements:** the meter `0x10000034` at (5, 5) 600 x 15, its text `0x10000035`, the recklessness band `0x100005EE`;
  the frame's top and bottom drag, its corners and sides resize.
- **States:** `0x10000042` jump ("Height"), `0x10000043` melee ("Power"), `0x10000044` missile ("Accuracy"),
  `0x10000045` data download.
- **Begin** (`0x4DB390`): the combat mode does nothing (the combat bar's meter carries it); the advanced combat mode
  takes the melee or missile state (and the band in melee with Recklessness trained); jump takes the jump state. The
  meter empties and the window shows.
- **Level** (`0x4DB1B0`) fills the meter for the mode it began with; **finish** (`0x4DB1E0`) empties it and hides the
  window.
- **Who begins it:** a jump (`CommenceJump`) in any stance; an attack with the advanced combat mode on.

The jump level is the movement owner's charge, not a presentation clock. On the installed client,
`GetJumpPowerLevel` (`0x56BD90`) returns at least 0.001 while charging, using the same build level as
the release. The build duration is 1.0 seconds, or 0.8 seconds in motion style `0x80000046`.
A live generated-character control through MovementCommands action `0x31` in peace measured
0.206, 0.402, 0.603 and 0.802 at those elapsed seconds, then 1.0 while held beyond one second;
release changed power-bar mode from jump to undefined. Native publishes `FPlayerMovement`'s active
release extent through the existing action-bar channel in every stance. A refused jump has no charge
to publish; release, loss of input and movement reset remove it. Both views read that same channel.

In a light-load bow control, stock sent no jump when Space and the stance key went down in the same input
batch. A press about 180 ms after the stance key and a press in settled peace both sent a jump on release.
The native Original View control had the same three outcomes.

## Keys

Retail's keys reach the same notices ([re/offsets/retail-keymap.md](../offsets/retail-keymap.md)):
- **Melee and missile:** Insert and Page Up step the power a sixth; Delete, End and Page Down attack low, medium and
  high.
- **Magic:** Insert and Page Up step to the previous and next tab; Delete, End and Page Down are the previous spell,
  cast, and the next spell; Ctrl takes the first or last; 1 to 9 cast a numbered spell.

### Attack during stance entry

In a generated-character stock control, the combat stance key and End (medium attack) pressed in the same
input batch from peace produced one targeted melee attack in all five attempts. At a power setting of 0.5,
the request followed the attack press by 524-531 ms and the armed swing followed it by 592-607 ms. Two
20-21 ms taps ended before the first sampled melee bar and still sent at about 528 ms. Attacks pressed about
40, 78 and 255 ms after the stance key also sent and swung. The charge starts at the attack press and a
release before the stance settles does not cancel it. With a bow, a same-frame tap also sent one targeted
missile attack at power 0.5, about 544 ms after the press.

Native retains the target and height from a press while entering melee or missile stance. It uses the press
time for charging and waits for the confirmed stance and ordinary attack readiness before sending. A lost
target or failed stance change discards the retained input. Native resolves attack keys and their overlapping
bindings after the input tick's stance callback. The same modifier and combat-mode rules apply in either
callback order, and the ordinary binding still runs in settled peace.

## How Original View hosts them

`UAcRetailCombatPanelDomain` draws both windows from the player's DATs and the action bar the bridge publishes:
- **The page:** by the action bar's presentation (spell, melee or missile); in peace the panel hides.
- **The spell list:** every bank has the same list id, so the first bank shows the open tab's favorites and the
  others stay hidden. A changed selection is scrolled fully into the view; manual scrolling stays in place
  while the selection remains the same.
- **Wielded caster:** the endowment snapshot drives the icon's visibility and the open tab's selected mark.
  The window blits the composed spell and caster drag icons with 3Alpha. The drag icon uses the caster's
  base icon, front overlay and effect colour. The inventory underlay remains on its slot.
  A press selects the endowment, a double-click dispatches the caster's use, and the examine press
  requests the caster's appraisal through the UI model. Hover shows the caster's name, the spell's name
  and the cast instruction through the hosted tooltip.
- **Native endowment:** The worker reads the confirmed player-owned held slot (`0x01000000`).
  A caster with a nonzero advertised Spell ID supplies the item, and the installed SpellTable supplies
  the spell metadata. The spell bar's local selection keeps a separate endowment bit for each tab.
  The open tab defaults to the endowment when no favorite is selected. Selecting a favorite clears
  that tab's bit, and selecting the endowment clears that tab's favorite.
  The worker rechecks the wielded item, spell and magic stance at dispatch. The source's useability
  chooses `Use` or `UseWithTarget` via the same item-use rules as the inventory. The action bypasses
  the ordinary unwield branch and waits for the server's `UseDone`.
- **The power bar:** shows while the client's power bar mode is jump or advanced combat.
- **Combat options:** the checkbox label, help tooltip and dot come through the resolved installed template.
  Each click goes to the serialized settings owner and the next character snapshot drives the checked state.

**Remaining gaps** (#5515):
- The AdvancedCombatUI option (not published).
- The data download state.
- The Cast button's target check is simplified: an untargeted (target type 0) or self-targeted spell, or any
  selected object.
