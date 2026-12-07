# UI target modes: use, examine and targeted use

How the 2015 client's UI picks an object for a pending action: the toolbar's Use and Examine with nothing
selected, and the use of an item that needs a target (a healing kit, a key, a salvage bag). The toolbar's
buttons are in [ui-toolbar.md](ui-toolbar.md), the targeted-use cursor in
[re/offsets/original-view-target-cursor.md](../offsets/original-view-target-cursor.md).

## The modes

`ClientUISystem::targetMode` (`+0x2C`) holds the pending mode; `SetTargetMode` (VA `0x5656E0`) replaces it.

| Value | Mode | Entered by |
|---:|---|---|
| 0 | none | |
| 1 | `USE` | the toolbar's Use (`0x1000019D`) with nothing selected, or the Use key with nothing selected (`ClientUISystem::UseObject(0)`, VA `0x565750`) |
| 2 | `EXAMINE` | the toolbar's Examine (`0x100001A5`) with nothing selected (`ExamineObject(0)`, VA `0x5657B0`; `ExamineSpell(0)`, VA `0x565810`) |
| 3 | `USE_TARGET` | using a targeted-useable item (`ItemHolder::UseObject`, VA `0x5898B0`): the item is stored, the mode set, and the chat prints `"Choose a target for the %s"` |

The only UI of a mode is the cursor; nothing on the toolbar changes. Modes 1 and 2 print no line.

## Completion (`ClientUISystem::ExecuteTargetModeForItem`, VA `0x5658D0`)

- **Mode 1**: uses the picked object (`ItemHolder::UseObject(iid, 0, 0)`). A picked object that is itself a
  targeted-useable item enters mode 3 for it.
- **Mode 2**: examines (appraises) the picked object.
- **Mode 3**: uses the waiting item on the picked object (`ItemHolder::TargetAcquired`, VA `0x589D20`, which sends
  UseWithTarget).

What completes it:

- A left press on a world object: the SmartBox pick (reason 7). The selection does not change.
- A press on an item-list slot (`UIElement_ItemList::HandleTargetedUseLeftClick`, VA `0x4E3160`). A spell slot
  only examines, in mode 2.
- A toolbar shortcut press (`gmToolbarUI::UseShortcut`, VA `0x4BDFE0`): the slot's item completes the mode, which
  is then cleared, also for an empty slot.
- The paper doll's figure picks the player.

## Leaving

Any mouse press leaves the mode once its own pick had its chance (`m_bLeaveTargetMode`): a press on nothing, a
right press or an empty slot only leaves it. Escape leaves it, and so does the end of the character session.

## Cursors

Mode 3's cursors (no target, a compatible target, an incompatible one) are in
[original-view-target-cursor.md](../offsets/original-view-target-cursor.md). Modes 1 and 2 use a category-6 cursor
enum: `0xC` plus found for USE, `0xA` plus found for EXAMINE. Their DIDs are not resolved.

## Mattekar

`UAcTargetedUseDomain` owns the three modes (`EAcTargetMode`): an item's use arms `UseTarget`, and the Original View
toolbar's Use and Examine with nothing selected arm `Use` and `Examine`. The Use key for a selected owned item goes
through the same inventory action as the toolbar, including entering `UseTarget` for a healing kit. A pick is a world click, a slot click in the
Inventory (Remastered or retail), a retail toolbar shortcut press (which then ends the mode, as `UseShortcut` does, so
a kit Use mode picks there arms nothing), or the doll's figure (the player). A spell slot (a spell bar favorite, a
spellbook row) is a pick in mode 2 alone: the spell is examined on the examination window's spell page. Mode 1 uses an
owned pick through the Inventory (an item that needs a target aims in turn) and anything else as a world use; the
player is never used. Mode 2 sends the examine verb, which queues an appraisal on the native backend.
Any press that picks nothing leaves the mode once released, a
right press at once; the press watcher sees presses on every surface, the hosted retail windows (the environment
panel, the combat panel, the spellbook) included. The mode lives in the Remastered world and in Original View while
retail's UI is hosted natively; inside retail's own frame the client has the input, and the mode leaves.

Differences from retail:

- Modes 1 and 2 wear mode 3's cursors (none under the pointer, else the compatible one, with no compatibility
  question); their own are not resolved.
- Mode 3's "Choose a target for the X." shows centre-screen, not in the chat.
- The Use and Examine keys with nothing selected do not arm modes 1 and 2; only the toolbar's buttons do.
- A mode 1 or mode 2 pick sent as an object command (a world use, an examine) also selects the object before it acts.
  Retail's pick leaves the selection as it was.
