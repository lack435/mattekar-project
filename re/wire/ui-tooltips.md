# UI tooltips: text, template, timing and item slots

How the 2015 client's UI shows a tooltip for the element under the pointer: where the text comes from,
the template it is drawn in, when it shows and goes, where it stands, and what an item slot says. The
pointer's entered element is in [ui-input.md](ui-input.md); element trees and properties in
[ui-panels.md](ui-panels.md); item slots in [ui-items.md](ui-items.md).

## Text and template (`UIElement::StartTooltipAtMouse`, VA `0x460E50`)

An element's tooltip text is the text its code set (`UIElement::SetTooltip`, VA `0x4618A0`; an item
slot's, a spell's), else its layout's StringInfo property `0x49`: a string-table reference (row and table,
usually `0x23000001` or `0x23000002`) or inline text. With no text there is no tooltip.

The template is the element named by the element's enum property `0x47` in the layout named by its
DataID property `0x48`; without `0x48` retail uses the element's own layout. In the 2015 DATs every
element that names a template names one of layout `0x21000041`: the item slots (layout `0x21000037`)
and the toolbar's selection text name `0x10000395` (`ToolTip_ObjectName`); the Inventory's Slots toggle
(`0x100005BE`) names `0x10000397`. Most elements with a `0x49` text name no template; Mattekar shows those in
`0x10000395`.

`UIElementManager::StartTooltip` (VA `0x45DF70`) drops any tooltip already up, creates the template as
a root element, and finds its text element: the one the call names, else the one the template root
names by enum property `0x4A` (every root of `0x21000041` names `0x10000396`). It sets the text, sizes
the text at its authored maximum width (`UITS_MAX_WIDTH`, 256 pixels for `0x10000396`), grows the root by
the text's change in size so the template's padding stays, wraps the text, and grows the root again by
any scrollable height past the text element's box.

When code sets new text on the element that owns the shown tooltip, `SetTooltip` resets the tooltip
(`UIElementManager::ResetTooltip`).

## Timing and placement

`UIElementManager::CheckTooltip` (VA `0x45B7C0`) runs each frame:

- With no hover started, the pointer in the window and no element holding the capture, the hover starts
  once the pointer has rested on the entered element for its float property `0x50` (seconds) or the
  manager's delay, 0.25 s, since the pointer last moved (`UIElement::MouseHover`, VA `0x462600`, which
  starts the tooltip for an element with tooltip text).
- A shown tooltip stays 10 s, then goes and the entered element is cleared, so a new one needs the
  pointer to move again.
- `UIElementManager::StopHover` (from `SwitchMouseOver`, when the entered element changes) ends the hover
  and the tooltip.

The tooltip stands at the pointer plus (+32, +32) screen pixels, both coordinates clamped inside the
viewport, follows the pointer while it moves within its owner, and takes no input. A press goes to the
element under the pointer, which takes the capture, so the tooltip goes and none starts while it is held.

## Item slots (`UIElement_UIItem::UpdateTooltip`, VA `0x4E2940`)

An item slot's tooltip is its object's name for a single item; for a stack of more than one it is
`sprintf("%d %s", stack size, plural name)`, for example `5 Pyreals`. This covers every item slot: the
toolbar's shortcuts, the Inventory's grid and packs, and the environment panel's lists.

### Missing plural names

Retail's `CACQualities::InqPluralNameString` (`0x590680`, existing retail reference) first asks
for string quality `0x14` (plural name). If it is absent, it derives a plural from string quality
`1` (name): append `es` when the last byte is lowercase `s` or `x`, otherwise append `s`.
This is a literal suffix rule, not English inflection; an explicit plural takes precedence.
The appropriate-name query uses the plural only when the displayed count exceeds one, before
the usual material-name composition.

The native core applies this fallback in `FormatItemStackName`. Its shared name query supplies
vendor selection/quotes, inventory slot tooltips, toolbar captions and hosted examination titles.
Live stock at Holtburg names both the unlimited vendor Arrow display stack and an owned stack
`1000 Arrows`; the examination title is `1,000 Arrows`. Native previously retained `Arrow` when
the public description omitted its plural. Singular display names and server-provided chat text
are separate paths and are not pluralized by this formatter. A drop and pickup control emitted
no item-name chat line on stock; chat text remains the wire text rather than being rewritten.

## Paper doll and spells

`gmPaperDollUI::UpdateItemSlotTooltip` (VA `0x4A5200`) sets the tooltip on the first row of the
equipment slot's list even when the row is empty. An empty row identifies the item class it accepts
and its action (wear, wield or activate). An occupied row names the item and its equipped state on
the first line, with the double-click removal action on the second. Clothing, armour and jewellery
use wear and take off. A weapon, shield, ammunition, trinket, cloak or Aetheria uses wield and
unwield for removal. Aetheria's empty hints distinguish the three colours.

Stock spellbook rows use `UIElement_ItemList::InsertSpellShortcut` (VA `0x4E4E40`) without the
combat bar's additional tooltip. In a live check, all seven populated spellbook rows returned no
tooltip from `StartTooltipAtMouse`, while an empty paper-doll row in the same client returned one.
`SpellCastSubMenu::AddFavorite` (VA `0x4C7C50`) sets the favorite's tooltip to its spell name and a
second line describing the double-click cast action. `gmSpellcastingUI::UpdateCastButtonTooltip`
(VA `0x4C7620`) sets a separate Cast-button tooltip using the open bank's selection and target.
It distinguishes an absent selection from an incompatible one. See the type-mask check and its
`0x8107` exception in [spell-rules.md](spell-rules.md#before-sending).

## World object names

The gameplay viewport element (`0x2100000F` / `0x10000037`) names the
object-name template `0x21000041` / `0x10000395` in its own properties
`0x48` and `0x47`. The SmartBox mouse-move and loop paths
(`0x4E6350`, `0x4E62B0`) ask for the world object at the viewport point.
When the result changes (`0x4E6760`), a nonzero object id with Show
Tooltips enabled becomes that viewport element's tooltip. Its text is the
object's `NAME_APPROPRIATE` name, with flags zero (`0x4E69B7` through
`0x4E6A04`). It is a name rather than an appraisal. With no object or
with the option off, the path clears the viewport element's tooltip.

Show Tooltips is bit `0x100` in the first player options word
(`PlayerModule::ShowTooltips`, VA `0x5D3D00`), player option 8. The
viewport element uses the ordinary tooltip manager's rest, placement and
expiry. The retail drag path can explicitly start the viewport tooltip at
once (`0x4E6A7A`); that is separate from ordinary world hover.

A physical drag of a ground Arrow over Oneros the Gem Seller shows the
Oneros name tooltip while the Arrow is still attached to the pointer. The
caption names the world object under the pointer.
The stock comparison at 1024x768 used the same resting pointer over Oneros
as the ordinary-hover control and returned the Arrow to its source before
mouse-up. The held frame establishes that the caption appears before drop.
Its first visible instant remains unmeasured.

## Mattekar

`FUiPanel` (AcClientCore, `AcUiPanel.h`) keeps code's tooltip text per element (`SetTooltip`; an item
slot's from `FUiItemSlot::Tooltip`) and answers `FindPointerTooltip`: the topmost shown element under the
pointer with tooltip text, code's over the layout's `0x49`, with its template (`0x48` / `0x47`, the
standard `0x21000041` / `0x10000395` where the element names none), its box, and its `0x50` delay. A
retail window draws a template from its own art (`CreateTooltipWindow`) and lays the text into the text
element its root names by `0x4A`.

`FAcRetailTooltipDisplay` (AcBridge) is the tooltip manager: the rest, the 10 s, the owner change, a
press or a drag putting it away until the pointer moves, and the placement. Every hosted retail window
(`UAcRetailWindowSurface`), the retail Inventory and the radar's blip names use it; templates are built
once per surface and kept. On the retail UI host a surface hands its shown tooltip to `UAcRetailUiDomain`
(`ShowTooltip`), whose host widget draws the one tooltip (the last shown) over every hosted window; off the
host a surface draws its own.

In Original View modes 1 and 2, the world picker supplies the cursor's object to
`UAcWorldTooltipDomain`. The bridge name reply takes precedence over its local
name. The retail UI host reads Show Tooltips from the current player module
and uses the standard template and display timer. A HUD hit or mouse look
hides the world tooltip. A game item drag over a world object starts the
same name tooltip without the hover delay. Losing the destination hides
it, and ending the drag returns to the ordinary hover timer.

Item slots carry `AcInventoryRetail::MakeItemTooltip` with the stack's plural from the name query
(`UAcInventoryDomain::FindStackPluralName`): the toolbar's shortcuts, the Inventory and the environment
panel's loot, vendor, trade, salvage and slumlord lists. A stack the pointer rests on is asked about
(`UAcWorldTooltipDomain::WantHoveredStackName`, after a quantity prompt's stack and before the selection's,
its name kept while it is hovered), so its tooltip turns from "5 Pyreal" to "5 Pyreals" once the client
answers. The retail Inventory drops Mattekar's rich item tooltip while its art has the template.
Vendor goods resolve the displayed stack from the original stock object's world-name answer. The
catalog's unlimited availability does not specify the displayed size. For example, stock with
unlimited availability on the Shoushi bowyer showed a 25-item stack in the goods list. A buy-list
stack uses the staged quantity and the same object's plural, where the name query supplied it.
A submitted slumlord stack remains eligible for the hover query while its pending payment row is
shown, including after the inventory snapshot drops the items. The name still comes from the client.

The paper doll supplies its placement or removal hint in the row's tooltip field. The spellbook
has no tooltip binding on its spell rows. The combat bar supplies favorite-slot text in that same
field and sets the Cast element's tooltip through `SetElementTooltip`. The [endowment icon](ui-combat-panel.md#how-original-view-hosts-them)
shows the caster's name, the spell's name and the cast instruction. Cast help uses the same
[target eligibility](ui-combat-panel.md#how-original-view-hosts-them) as the button and click handler.

## Not covered

- The toolbar's truncated selection text (`0xD0`).
- An element that names a template without `0x48` uses the standard layout, not its own.
- Retail's string variables (StringInfo tokens) in a `0x49` text.
