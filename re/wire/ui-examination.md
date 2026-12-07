# UI examination window

How the 2015 client shows what the player examines: the floating examination window, which waits for the appraisal of
the object examined and shows it on one of four pages (item, creature, character, spell). The item page's lines, their
order and their words are in [re/offsets/item-examine-panel.md](../offsets/item-examine-panel.md); the examine target
mode is in [ui-target-modes.md](ui-target-modes.md); the window's placement and saved options are in
[ui-layout-state.md](ui-layout-state.md). VAs are from the disassembly.

## The window

`gmFloatyExaminationUI` (element type `0x1000004C`), a `gmExaminationUI` (type `0x1000001C`) with the floating frame,
layout `0x2100006B` (`classic_floatyexamination`), root `0x100005F2`, 310 x 400. The gameplay layout places it as
`0x100005F7` (tag `EXAM`, window id `0x07`) at (180, 128), hidden; input action `0x10000030` toggles it.

- **Limits:** width and height from 310 x 400 to 2000.
- **Title row:** the displayed name `0x1000012D` (5, 5) 300 x 20; the title drag area `0x10000529` under it; the close
  button `0x100005F3` at (284, 8) 14 x 14, in the row's right end.
- **Pages,** each at (5, 30) 300 x 365, one shown at a time:
  - `0x1000012E` `ItemExamineUI`: the text `0x1000013C` (4, 0) 280 x 286 with its scrollbar `0x1000013D`; the
    inscription paper `0x10000137` (0, 291) 300 x 74 under the inscription `0x1000013E` (4, 291) 276 x 57 (300
    characters at most; state `0x10000050` is the uninscribed one) and its signature `0x1000013F` (4, 348) 292 x 17.
  - `0x10000140` `BasicCreatureExamineUI`: the creature page and the character page share it. The creature's header
    `0x1000014D` (0, 0) 226 x 60 holds its type text `0x1000014E` (6, 2) 222 x 54; the character's `0x1000014F` (4, 0)
    226 x 60 holds the heritage, profession and PK texts `0x10000150` to `0x10000152`, 222 x 18 each, one under
    another. Right of a divider, the labels `0x1000014A` ("Character") and `0x1000014B` ("Level") over the level
    value `0x1000014C` (237, 30) 56 x 28. Under the header's divider the paper doll `0x10000148` (a viewport, type 13)
    and over it the attributes list `0x10000149`, both (0, 68) 300 x 265; the allegiance name `0x1000053A` (0, 258)
    292 x 20; the extra-info list `0x10000335` (0, 278) 292 x 87.
  - `0x10000153` `SpellExamineUI`: school, icon, mana, duration, range, text and the formula's icons.
- **Frame:** the `_Locked` pieces `0x10000673` to `0x1000067A`; unlocked, the borders `0x1000067B` to `0x10000682`:
  the top border drags (type 2), the corners and the other borders resize (type 9).

The layout's top level also holds the two lists' row templates, 292 x 20 each, a label `0x1000012A` and a value
`0x1000012B`: `0x10000166` (`BasicCreatureAttributeInfo_Template`: the label 128 wide at the left, the value 256
wide at x 27, right-justified, over it) and `0x10000337` (`BasicCreatureExtraInfo_Template`: the label 125 wide, the
value 162 wide at x 128, right-justified, truncated to fit). The dump does not show which list names which template;
the names pair them.

The other examination layout, `0x2100001C` (`classic_examination`, root `0x1000012C`, 300 x 362), is the docked one. Its
item page also has a value text `0x10000138`, a burden text `0x10000139` and the item's icon `0x1000013A`. The gameplay
layout does not use it, so the floating window has none of the three.

## Examining an object

Right-clicking an occupied Inventory slot (the grid, the main pack, a side pack) or the paper doll's figure selects
the item and requests an examination; the main pack's item is the player, who is examined. A left click on either
pack selects it too (the main pack, the player). The selected item appears in the toolbar, and the floating
Examination window opens when its appraisal arrives. The hosted Inventory
takes this path through the same examine request as the bound Examine action. So does every page of the
environment panel (#7127): a right press on an item of the loot, vendor, trade, salvage or slumlord page examines
it.

`ClientUISystem::ExamineObject` (`0x5657B0`) with an object sends the examine notice; with none it enters the examine
target mode. `gmExaminationUI::RecvNotice_ExamineObject` (`0x4ABB30`) then, for a nonzero object:
- marks the UI busy, unless an examine is already waited on;
- records the object as the one waited on (`awaiting_appraisal_ID`);
- sends `CM_Item::Event_Appraise` for it;
- forgets the object shown (`current_appraisal_ID` = 0).

The stock busy cursor `0x06004D74` applies as the request leaves and releases
with the matching reply. Native Original View sets it when Examine is queued and
clears it on the reply, a spell Examine, or session loss.

## The answer

`gmExaminationUI::SetAppraiseInfo` (`0x4ADE60`) takes an appraisal only for the object waited on or the object shown;
every other answer is someone else's.
- **The examine's answer:** the busy mark goes, the object becomes the one shown, and the window shows at the end.
- **Another answer for the object shown** fills the page again but does not show the window.
- **The page:** an appraisal without a creature profile (`AppraisalProfile::InqCreature`) is an item's, whatever its
  item type. One with a creature profile is a character's when it carries string 5 or int 261, else a creature's.
  ACE sends the creature profile on a failed appraisal too (health alone;
  [ui-semantic-events.md](../offsets/ui-semantic-events.md)), so a failed creature shows the creature page; a failed
  player's appraisal shows it too when it carries neither property (not checked live). Spells come another way
  (`ExamineSpell`).
- **The title** (`SetTitleText`, `0x4ADCB0`): string 52 when the appraisal has it, else the object's name in the
  form for its count, and its stack size. A count above one reads `"<count> <name>"`, the count with thousands
  commas; otherwise the name alone.
- **Then** the page is given the object and fills from the appraisal, told whether the object is a new one; it becomes
  the active page (`SetActiveExamineUI`, `0x4AB7A0`, shows it and hides the other three).
- Nothing happens when the client holds no object for the id.

`UseTime` (`0x4AB8B0`): while the window shows, outside peace mode, it appraises the object shown again every 0.75
seconds when the creature or the character page shows.

## The item page

`ItemExamineUI` (constructor `0x4ABB70`) finds its elements under `0x1000012E`. Its `SetAppraiseInfo` (`0x4B7ED0`):
1. The icon, when the page has one: the object's icon, drawn plain.
2. The value and burden fields, when the page has them: `SetValueText` (`0x4AE0E0`) writes `Value: ` and the value
   with thousands commas (`Value: ???` without one); `SetBurdenText` (`0x4AE390`) writes the burden and
   ` Burden Units` (`Unknown Burden` without one).
3. The text is cleared, and the inscription set (below).
4. Without a value field (the floating window), `ShowValueInfo` (`0x4AE220`) puts `Value: 1,234` (or `Value: ???`) in
   the text; without a burden field, `ShowBurdenInfo` (`0x4AE500`) puts `Burden: 250` (or `Burden: Unknown`).
5. The rest of the lines, in the order of [item-examine-panel.md](../offsets/item-examine-panel.md) section 1.
6. A new object's text scrolls back to its top.

`AddItemInfo` (`0x4AE020`) adds a line to the text: after one newline when it joins the paragraph before, after two
when it starts a new one, and after nothing when the text is still empty.

Retail leaves a blank line before the weapon and coverage block and again before special
properties, even when either block has no rows. A plain shirt has one blank line before
coverage. A Sack has three blank lines between Burden and the capacity sentence because
capacity starts a new paragraph.
The comma-separated `Properties: ...` line has no final period. The sale restriction appears
on its own as `This item cannot be sold.`.

Stock in Cragstone showed a writable Book's count as its own paragraph
after Properties: "2 of 50 pages full." The read-only Welcome Letter showed
the same format after its use instructions and before its description.
Both counts come from the item-detail record.

The armor protection word uses the appraisal's float modifier before the
displayed armor is rounded. At the boundary, float `0.8f` reads Average
and its immediate predecessor reads Below Average. Both can show the
same armor value. See [the stock captures](../offsets/item-examine-panel.md#2-formats).

**The inscription** (`SetInscription`, `0x4AE670`): the field returns to its uninscribed state and both texts clear.
- **An item that takes no inscription** (its description's inscribable bit, or a hook's hooked item) hides the field
  and the signature.
- **No scribe** shows the `<Inscribe here>` prompt.
- **A scribe but no words** shows both, blank.
- **Words** put the field in state 1 with the words, and the signature `--` and the scribe's name. A PSR also sees
  ` <account>`.

Who may edit it is `SetInscriptionEditableState` ([AcInscriptionDomain.h](../../ue/Plugins/AcBridge/Source/AcBridge/Public/AcInscriptionDomain.h)
carries the rule).

In Cragstone, clicking the inscription field of an owned Book let the
player type into the parchment. Clicking away saved the words and showed
the scribe. The action and authority are described in
[item-inscription-actions.md](item-inscription-actions.md).

In the hosted window an edit stays with the item that opened it. Leaving
the field commits through the inscription authority, which checks the item
again before sending and refreshes the text and signature by appraisal.
Loss of the character session discards the draft.

## The creature and character pages

`BasicCreatureExamineUI` (constructor `0x4AD0B0`) finds the level value, both headers, the paper doll, the misc list
and the attributes list under `0x10000140`, and fills the attributes list once, from the list's first template, in
this order: Strength, Endurance, Coordination, Quickness, Focus, Self (`AttributeInfoRegion`), then Health, Stamina,
Mana (`Attribute2ndInfoRegion`, current over maximum; Health alone shows its share). Each row's label is the
attribute's name and its tooltip the attribute's description. `CharExamineUI` (`0x4AD740`) adds the heritage,
profession, PK and allegiance texts; `CreatureExamineUI` (built in `gmExaminationUI::PostInit`, `0x4ADA20`) its type
text `0x1000014E`.

**Showing:** `CreatureExamineUI::Show` (`0x4AB920`) shows or hides the shared field and the creature's header;
`CharExamineUI::Show` (`0x4AB950`) the field and the character's header. `SetActiveExamineUI` hides the other pages
before it shows the active one, so the field stays shown between the two.

**Filling:** `Init` (`0x4ABD40`) puts a copy of the object's physics object in the paper doll, turned to face the
viewer and framed by its bounding box. Then the page's `SetAppraiseInfo` (the creature's `0x4B4690`, the
character's `0x4B4EF0`) writes its header and misc rows, and ends in `BasicCreatureExamineUI::SetAppraiseInfo`
(`0x4B4610`):
- **The level** (`0x4B4510`): int 25 when above zero, else `???`.
- **Each attribute row** (`AttributeInfoRegion::Update` from an appraisal, `0x4F29F0`): the value, or `???` when the
  profile has none (zero). The value uses the yellow font 3 on a failed appraisal, else 1 or 2 by the attribute's enchantment bit.
- **Each vital row** (`Attribute2ndInfoRegion::Update` from an appraisal, `0x4F2AE0`): `???` when the current or the
  maximum is zero; else, with a successful appraisal, `%d/%d (%d %%)` for health (current, maximum, its share by
  `MulDiv(100, current, maximum)`) and `%d/%d` for stamina and mana; with a failed one, `%d %%` for health and
  `???` for the others. Same fonts as the attributes.
- **The misc rows** (`AddLineToMiscInfo`, `0x4ABF30`): each row from the misc list's first template, the label and
  the value in a font the caller passes (1 or 2 for the Society row). Their words and order are in
  [ui-semantic-events.md](../offsets/ui-semantic-events.md), "Player and creature examine text".
- **The character's fill** also writes the rank title and name over the window's displayed name.

Stock in Cragstone showed the other player's full figure and visible armor in
the shared viewport, and a centered figure for Gladiator Diemos even when
the appraisal failed. The figure draws above the glass and its dividers, with
the attribute and misc text still readable on top.

The stock player and Carpenter Wasp examination clones finish with the setup's
default placement (0) and no active sequence node. The original Wasp continued
playing `0x03000A67` while four separate appraisals drew the same portrait pose.
The player portrait retained the worn appearance while the dagger in the
world figure's hand stayed outside the portrait.

The hosted native figure uses the appraised actor's own dressed parts in the
setup's default placement. It holds the resulting drawing across later world
frames, refitting it when the viewport is resized. A fresh examine refreshes
the figure's appearance. Background appraisals can update text while the
figure stays held. An item or spell page takes the figure away.

The portrait and attribute list intentionally share the authored rectangle.
The hosted page places the portrait under the attribute and misc text.
For the stock Wasp, player, and Town Crier clones, the camera looked along
AC +Y with its X and Z at the center of the posed bounding box. The Y value
was the box's near face minus half its height divided by `tan(22.5 deg)`.
For example, the Wasp box ran from `(-0.68448, -0.24551, 0)` to
`(0.77998, 0.59883, 1.82162)` and the camera stood at
`(0.04775, -2.44440, 0.91081)`. The box includes the figure's placement
origin. The viewport's aspect ratio then determines the horizontal field.

The 0x00C9 success word can be zero while int 25 and the health pair are present.
Stock in Cragstone showed Gladiator Diemos at level 135 with Health 100 % and
unknown attributes, stamina and mana after a failed appraisal. Both views keep
the reported level and show only the health share from an unsuccessful creature
appraisal. Remastered also shows its appraisal failure message.

### Native character and creature detail

Both views consume the same examine entries from the native reply. A reply
with a creature block and either string 5 or int 261 takes the character page.
On a successful character appraisal, ints 113 and 188 select the gender and
heritage from the installed character-generation data. Int 261 selects the
profession in the title catalog, or string 5 supplies an NPC's profession.
Player-killer status follows the target's public description. String 47 is
shown as the allegiance name when int 30 is at least 1. The installed rank
title can prefix the character's name at that rank. Without a resolved rank
title, the character's name is used for the headline. In a stock Cragstone
appraisal, Futigofe had gender 1, heritage 3, profession 14, and rank 1,
shown as Male Sho, Wayfarer, and Jinin +Futigofe. Town Crier carried gender
2, heritage 1, and the profession string Herald.
The stock self-appraisal also read int 35 as 1 and displayed its follower
count on the Alleg. Monarch row.

When the successful character reply carries the base-armor block, its nine
values make the three regional rows in wire order. A present zero is shown as
zero. Without that block, the panel omits the rows. The creature page can
also show the name of a recognized type from int 2 when that key is present,
including on a failed reply. Failure still withholds the exact attributes,
armor, and ratings.

The Cragstone stock appraisal of Gladiator Diemos read int 2 as 13 and showed
Golem even though the appraisal failed. Futigofe's successful appraisal read
damage rating int 307 as 5, displaying Rating: 5/0 for Dmg/CritDmg. A disposable
Town Crier with critical damage 7, damage resistance 3, and critical damage
resistance 11 showed Rating: 0/7 and Resist: 3/11. Its appraisal read those
values from ints 314, 308, and 316 respectively. Each row appears if either
member of its pair is nonzero.

## The spell page

`SpellExamineUI` (constructor `0x4ABFD0`) finds its elements under `0x10000153`: the school text `0x1000015E` (6, 2)
232 x 38 beside the spell's icon `0x1000015F` (244, 6) 32 x 32; the mana `0x10000160` and the duration `0x10000161`
on one row (11, 52) 278 x 19, the mana left-justified and the duration right; the range `0x10000162` (11, 71) under
them; the text `0x10000163` (11, 100) 264 x 168 with its scrollbar `0x10000164`; the static `FORMULA` label
`0x10000165`; and the formula list `0x1000032D`, a one-row list box at (134, 298) 32 x 32, whose layout x and width
the constructor keeps. Its rows come from the window layout's top-level `0x1000032E` (32 x 32), whose one child
`0x10000330` is the "not held" overlay (image `0x06004CC2`).

**Reaching it:** `ClientUISystem::ExamineSpell` (`0x565810`) with a spell raises the examine-spell notice (with none it
enters the examine target mode, as `ExamineObject` does). Two places call it with a spell: the item list's examine
message on a slot holding a spell (the spell bar's favorites, the spellbook's rows), the same message that examines
an item slot's object; and the examine target mode's pick of a spell slot (`ExecuteTargetModeForSpell`, `0x565910`,
which takes a spell in mode 2 only). `gmExaminationUI::ExamineSpell` (`0x4B7520`) then drops an object examine waited
on, forgets the object shown (and appraises object 0), fills the page, makes it the active page and shows the window.
Nothing goes to the server: the page fills from the client's own spell table.

**Filling** (`SpellExamineUI::ExamineSpell`, `0x4B6E30`), for a nonzero spell, looked up without a check (an unknown id
fills from an empty spell):
1. The formula's rows are deleted, the duration and the text cleared.
2. The window's displayed name is the spell's name.
3. The school: `School: ` and the school's name: War Magic, Life Magic, Item Enchantment, Creature Enchantment, Void
   Magic for schools 1 to 5, else `None`.
4. The mana (`SetManaText`, `0x4B6A60`): `Mana: ` and the base mana with thousands commas, `0` for none; then
   ` + %d per target` when the spell costs more per target (`Mana: 1,200 + 10 per target`).
5. The duration: none for a spell without one (-1 or none at all); `Duration: %u sec.` under a minute; else
   `Duration: %u min.` in whole minutes (90 seconds read `1 min.`).
6. The range (`DetermineSpellRange`, `0x4AD7D0`): the spell's skill, or the highest of the five magic skills when it
   has none, at its level from `InqSkillLevel` (the trained start and the ranks bought; no attribute part, no buffs);
   the range is the range per skill times that level plus the base range, at most 75 metres, shown as
   `Range: %.1f yds.` in yards, and no line at all for a range of 0.
7. The text: the description, then, when the formula has components, a blank line and `COMPONENTS:`, and a line of
   five spaces and the component's name for each component it shows. A line joins the text after a newline unless the
   text is still empty.
8. The icon: the spell's composed icon, as the spell bar draws it.
9. The formula (`GetAppropriateSpellFormula`, the one a cast uses: the scarab-only formula with an augmentation in the
   spell's school or that school's magic pack held, else the formula customized for the account). The list is moved
   and widened so its icons sit centred on its layout spot: x = 134 - 16 x (n - 1), width 32 x n for n components
   (n = 8: x 22, width 256). Each component the component table knows, with an icon, gets a row with the component's
   icon and its text line; an unknown one gets neither.
10. `UpdateComponents` (`0x4AC1A0`): a row whose component the player holds none of (by its weenie class, through the
    component tracker) shows its overlay, so the icon reads ghosted; a held one hides it. The tracker's change notice
    runs it again, so the ghosting follows the inventory. Only the icons ghost, never the text lines.

## Following the selection

`gmExaminationUI::RecvNotice_SelectionChanged` (`0x4AB750`) acts while the window shows and its
`m_examineNewlySelectedItem` flag is set. With a selection, it examines it (`ClientUISystem::ExamineObject`); with
none, it hides the window. The constructor (`0x4AB630`) sets the flag and nothing in the 2015 client clears it, so the
window always follows the selection while it shows.

## Closing

The close button hides the window. The floating window's own `OnChildAction` handles it; that function was not read.

## How Original View hosts it

`UAcRetailExaminationDomain` draws the window from the player's DATs.
- **What it waits on:** every Examine path sends the examine verb through `UAcBridgeInput::SendObjectCommand`, which
  keeps the last object asked about. A background appraisal (the Inventory's queue, the world tooltip's) goes its
  own way, so it never opens the window. Both backends answer through the UI model's appraisal event.
- **The page:** picked as retail picks it: the creature profile, then `FAcUiAppraisal::bCharacter` (the native
  backend reads string 5 and int 261; the bridge carries the client's own character page's words, so a character is
  an answer the client filled that page for).
- **The item page:** the title as `SetTitleText` makes it. The text is the target frame's examine lines
  (`AcTargetAppraisalContent`) a line each, a blank line between groups, without the inscription. The inscription
   field follows the item detail's inscription record. Book page counts use
   the stock paragraph here and the labelled row in the Remastered details.
- **The creature and character pages:** the level, the attribute rows and the vitals as above, from the appraisal's
  creature profile and level. The headers, the misc rows and a character's rank title over the window are the words
  the client's own page wrote (the bridge's examine text, v156); the allegiance name is cleared on a creature's page.
- **The spell page:** a right press on a spell bar favorite (the combat panel) or a spellbook row is the list's
  examine message and calls `UAcRetailExaminationDomain::ExamineSpell`; so does a left press on either while the
  toolbar's Examine mode is armed (`UAcTargetedUseDomain::AcquireSpell`). A right press while a target mode is armed
  only leaves the mode. The page fills each frame from the installed spell and component tables
  (`IAcOriginalViewUiAppearance::FindRetailSpell`, `FindRetailSpellComponentById`); the formula is `AcCore`'s cast
   rule, customized with the active retail client's taper seed or the native backend's lobby account. The overlay
   shows while the inventory holds none of the component's weenie class (`UAcUiInventoryModel::CountHeld`), so it
   follows the inventory. An object examine answered later replaces the page, and a selection is examined as before.
- **Selection and close:** as retail's, except that a selection of the object waited on or shown is not examined
  again: Mattekar's examine selects what it picks, and that selection arrives after the examine.

### Native item detail

For item responses, the native session retains the same appraisal generation for
the compact UI event and the supplementary item-detail record. The item-detail
record uses the property keys in the shared protocol and
[item examine observations](../offsets/item-examine-panel.md). A successful
reply can supply wield and activation requirements, spellcraft, mana, the spell
list, use text, restoration, page count, remaining uses, description, and item
properties. An absent key leaves its presence bit clear. A present zero, such as
zero uses remaining, stays distinct from an absent key. The inscription text is
string 7. For display descriptions, string 16 takes precedence over string 15:
the Heal Self scroll has both and the stock page shows the inscribed-spell text
from string 16. The Academy Healing Potion, Welcome Letter and Iron Salvaged have
only string 15 and show it in stock. The weapon profile supplies launch velocity,
while the public object description or hook profile supplies valid locations and
ammunition type.

The item use and activation fields follow the gates in the item examine
observations. A healer's int 90 is a skill bonus and float 100 is a restoration
fraction. Hook flags also identify healers and lockpicks, and a reply with a
hook profile omits the hook's own capacity. Skill labels for use requirements
can come from the player's available skill catalog.

A failed item appraisal can still report uses remaining. Bool 63 takes
precedence when set, followed by the count from int 92, including zero.
A healer or lockpick with neither value shows Unknown.

Wearable coverage uses the public description's priority layers for the body.
Head and hands use their dedicated equip locations, even with zero priority. For example,
the Baggy Tunic can equip at chest, abdomen and upper arms (valid locations
`0xE`), but its priority `0x28` covers only Chest and Upper Arms in stock.
The Leather Cuirass (`0xC00`) covers Chest and Abdomen, Loose Pants (`0x16`)
cover Abdomen, Upper Legs and Lower Legs, Shoes (`0x10000`) cover Feet, and the
Platemail Hauberk (`0x3C00`) covers Chest, Abdomen, Upper Arms and Lower Arms.

The spell IDs from a successful item appraisal resolve against the installed spell
table. The spell model exposes those definitions without adding the spells to the
player's learned list. The supplementary record and its available spell definitions
follow the bounded appraisal cache and clear on character change. Original View
Examination, Remastered Target Details, and the Inventory tooltip use the same
item-detail facts.

**Not hosted** (#5403):
- On the spell page: the range reads retail's `InqSkillLevel` (the trained start and ranks) from the core's
  character projection, the default on both backends. A character the bridge alone supplies (the core projection
  unavailable) has only the base value, which adds the attribute part, so its range reads longer. The
  scarab-only formula does not see school augmentations, only the school's magic pack. When the active player's seed
  is unavailable, the page uses the spell table's uncustomized formula.
  The component icon is the component's plain icon, not `GetSpellComponentIcon`'s composite. The appraise of object
  0 is not sent.
- The rows' fonts (enchanted and failed values), and the attribute tooltips.
- Creature type labels outside the observed native type map, marked armor values, and further character misc rows.
- Editing the inscription, the busy mark, and `UseTime`'s refresh.
- String 52 in item titles, and a PSR's scribe account.
- The toggle action and the saved visibility.
