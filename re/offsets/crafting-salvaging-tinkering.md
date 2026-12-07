# Crafting, salvaging, and tinkering

Retail behavior and client seams for Mattekar's native crafting, salvaging, and
tinkering UI (ADR 0040; `bridge/src/crafting_capture.cpp` for the UST session and
salvage submit/result, `inventory_operation_dispatch.cpp` and `inventory_operation_hooks.cpp` for
source-on-target use and the confirmations). Player options 26 (`UseCraftSuccessDialog`) and 34
(`SalvageMultiple`) go through ADR 0021's Settings transaction
([player-options.md](player-options.md)). Module-relative RVAs.

## Retail UST (salvage) behavior

- Using the UST (Ust, WCID `0x000050A6`) through the ordinary use path opens the
  Salvage panel directly: `WARNING: Items in this panel will be destroyed!`, fifteen
  visible staging cells (a horizontal scrollbar for more), one `Salvage` button, and
  a close control. It can coexist with the Inventory panel.
- Dragging an item in stages a reference in the next free cell (drag order kept); the
  item stays in its backpack slot and the inventory generation does not change.
  Dragging a staged icon back onto its item unstages it. Closing the panel cancels
  staging without changing inventory.
- Local rejection (e.g. a lockpick) leaves the strip empty with no explanatory text.
- Dropping a container (`Adding contents of Sack`) expands its current children:
  `gmSalvageUI::AddContainedItems` recursively offers every leaf to `AddItem`.
  Reagent-like children are not staged.
- **`SalvageMultiple` off = first accepted material group only.** `AddItem`
  establishes the panel material from the first accepted leaf, and `IsItemSuitable`
  rejects a different material only while the option is off. Submitting a mixed
  strip with the option off salvages only the first group; the rest stays in
  inventory with no error. The server has no such filter and would process every
  valid IID in a list, so Mattekar must reproduce the option's constraint itself.
- With the option on, a mixed batch reports all material groups in one chat line;
  the strip clears and the panel stays open.
- Output is material bags: each bag is one inventory node with item type
  `0x40000000`, its yield encoded in the name (`stack_size` stays 1), split into
  100-unit bags plus a remainder (e.g. `You obtain 189 Gromnie Hide (ws 7.00) ...` ->
  a 100 and an 89 bag).

### Output-capacity hazard

ACE `Player_Crafting.cs` `HandleSalvaging` consumes every input
(`TryConsumeFromInventoryWithNetworking`) before creating output bags
(`TryCreateInInventoryWithNetworking`, return value unchecked). `AddSalvage` splits
by the salvage weenie's `MaxStructure` (fallback 100) and `CalcNumUnits` can yield
several bags per source, so a nearly full pack loses output while the result message
still reports the calculated yield. Mattekar keeps the server's behavior: a
deterministically proved shortfall requires an explicit confirmation but may
proceed; unknown or random capacity does not block; the result surface reconciles
the reported yield against observed inventory, reports potentially undelivered
output, and never retries.

## Retail source-on-target (tinker) behavior

- Using a salvage bag enters the target cursor (`Choose a target for the <bag>`). An
  incompatible target reports `Cannot use the <bag> with the <target>` and changes
  nothing.
- A compatible target with `UseCraftSuccessDialog` off shows the client-local
  prompt `Are you sure you want to apply the Salvage to the <target>? The <target> may
  be destroyed.` (Yes/No). `No` keeps both items. `Yes` consumes the bag, keeps the
  target IID, and reports `<player> successfully applies the Iron Salvage
  (workmanship 8.00) to the <target>.`
- With the option on, the client skips that prompt and submits; the server may then
  send a type-5 chance confirmation (`You determine that you have a 100 percent
  chance to succeed. Continue?`). The two prompts are alternatives, not duplicates.
- A failed tinker can destroy both the source and the target; ordinary crafts (e.g. a
  dye pot on clothing) can consume the source and add a new output IID.
- The tinker count is appraisal STypeInt `171` (absent until the first tinker);
  item-detail slot 14 ([item-detail-appraisal.md](item-detail-appraisal.md)).

### How the server ends a use-with-target (live, 2026-09-28)

Every answered use-with-target ends in one `UseDone` GameEvent, and a refusal can
arrive before it as a `WeenieError` / `WeenieErrorWithString`. Proved with
`re/tools/frida/use_done_probe.js` on Re against ACE (send
`Event_UseWithTargetEvent` + `IncrementBusyCount` on the `Client::UseTime` main
loop, the tail of `ItemHolder::TargetAcquired` without its local checks):

| Case | What arrived (within ~15 ms of the send) |
|---|---|
| Healing kit on yourself at full health | `WeenieErrorWithString(0x04FF, <name>)` then `UseDone(0)` |
| Healing kit on a sword (no use) | `UseDone(0)` only |
| Incomplete Ceramic bag on leggings | `UseDone(0x0437)` (`YouDoNotPassCraftingRequirements`; the separate server chat line is `The material is not complete!`) |
| Incomplete Ceramic bag on a sword, bracelet, hammer, wand (no recipe) | `UseDone(0)` only |

`m_cBusy` went 0 -> 1 at the send and back to 0 in `UseDone` every time. So a
`UseDone(0)` with no error and no inventory change is "no effect", not success.

The client also formats a nonzero UseDone through its shared failure handler.
For `0x0437` that sentence is the generic crafting-requirements refusal; it is
distinct from the specific server chat line above. See
[the UseDone display path](../wire/inventory-events.md).

Salvage bags carry their units as `PublicWeenieDesc` `_structure` /
`_maxStructure` at `ACCWeenieObject + 0xF0` / `+ 0xF4` (retail's
`UIElement_UIItem::UpdateStructureDisplay` meter; ACE splits bags by
`MaxStructure`, 100). The bridge publishes them on the inventory node (v104).

## Client seams

| RVA | Entry point | Behavior |
|---:|---|---|
| `0x1898b0` | `ItemHolder::UseObject` | cdecl source use: formal 1 source IID, formal 2 selects targeted use, formal 3 zero. |
| `0x165750` | `ClientUISystem::UseObject` | thiscall `(ui, source_iid)`; delegates to `ItemHolder::UseObject(source, 0, 0)` and lets the client establish target mode and the targeting-source identity. |
| `0x1656e0` | `ClientUISystem::SetTargetMode` | thiscall `(ui, mode)`, `ret 4`. Mode zero leaves targeted use and updates the cursor. |
| `0x188350` | `ItemHolder::TargetCompatibleWithObject` | cdecl `(target_iid, source_iid, quiet, announce)`, result in `AL`; no state change. `quiet` 0 prints the refusal line, `announce` 1 prints "Using the X on Y". Production calls it `(target, source, 0, 1)` under quiet system text as a fail-closed precheck before target mode (a false result terminalizes immediately instead of timing out). The v106 target-mode hover question (#1946) calls it `(target, source, 1, 0)`, which prints nothing. |
| `0x2ad3e0` | `CM_Inventory::Event_UseWithTargetEvent` | cdecl `(source_iid, target_iid)`; the native call site pushes target then source. |
| `0x15a8c0` | `IAsheronsCallImpl::UseObjectOn` | `ret 0x0c` wrapper whose leaf calls `ItemHolder::UseObject(iid, 1, 0)`. Not usable: `APIManager::GetACPlugin` is null without Decal, and it bypasses the destruction-warning branch. |
| `0x189d20` | `ItemHolder::TargetAcquired` | **Caller-cleanup (plain `ret`)**, takes the picked target IID. Consumes and clears the targeting-source IID at global RVA `0x471ae4`, reruns compatibility, and routes salvage sources (item type `0x40000000`) through the client-local warning. A wrong ABI here corrupted the stack. |
| `0x167790` | `ClientUISystem::TargetedUsageConfirmation_Salvage` | `(source_iid, target_iid)`, `ret 8`. Builds the prompt, stores source/target under dialog properties `0x1000003d`/`0x1000003e`, and registers `TargetedUsageCallback` via `DialogFactory::MakeCallbackDialogInCurrentUI` (`0x078830`). |
| `0x166ee0` | `ClientUISystem::TargetedUsageConfirmation_ManaStone` | Same shape as the salvage warning (on-disk disassembly, #1945): `(source_iid, target_iid)`, `ret 8`, ECX overwritten before any read; prologue `55 8B EC 83 E4 F8 81 EC 1C 01 00 00`. `TargetAcquired` calls it for a mana-stone source (item type `0x80000`) whose target is not Retained (`_bitfield & 0x1000000`, else the chat line "You cannot drain ... Retained"). Asks "Are you sure you want to attempt to destroy your <name> and drain its mana into this stone?" (`<name>` is the target's `ACCWeenieObject + 0x9C` PString) and registers the same `TargetedUsageCallback`. Hooked best-effort on the prologue; published as the local confirmation with that text. Live 2026-09-29: Keep cancels with both items kept; Use drains (the target is destroyed, the stone stays). |
| `0x166700` | `ClientUISystem::TargetedUsageCallback` | Reads response property `0x92`; only an affirmative response with both IIDs nonzero calls `Event_UseWithTargetEvent(source, target)` and enters the busy/use state. |
| `0x1d44c0` | `PlayerModule::UseCraftSuccessDialog` | thiscall getter, option 26, bit 31 at `PlayerModule+0x8c`. Zero = client-local warning; one = server chance confirmation. |
| `0x1d4a50` | `PlayerModule::SalvageMultiple` | thiscall getter, option 34, bit 7 at `PlayerModule+0x90`. |
| `0x164e40` | `ClientUISystem::Handle_Character__ConfirmationRequest` | thiscall `(ui, type, context, PString*)`, `ret 0x0c`. Type 5 (craft case at VA `0x00564ec8`) forwards `(text, context)` to the notice below. |
| `0x2a34e0` | `CM_Character::SendNotice_CraftInteraction_ConfirmationRequest` | cdecl `(PString*, context)`, returns true in `AL`. The bridge suppresses this leaf only after publishing the request-bound type-5 snapshot. |
| `0x2a2030` | `CM_Character::Event_ConfirmationResponse` | cdecl `(type, context, response)`; serializes game action `0x0275`; zero declines, nonzero accepts. |
| `0x164f20` | `ClientUISystem::Handle_Character__ConfirmationDone` | thiscall `(ui, type, context)`, `ret 8`; dismisses a native confirmation dialog. |
| `0x1656a0` | `ClientUISystem::Handle_Item__UseDone` | thiscall `(ui, etype)`, `ret 4`; entry `mov eax, [0x871354]` (5 bytes). Server completion: decrements `m_cBusy` (UI system `+0x14`) inline, and a nonzero `etype` (a WeenieError code) goes to `HandleFailureEvent`. Hooked (v104): it ends a use-with-target. |
| `0x165610` | `ClientUISystem::IncrementBusyCount` | thiscall `(ui)`, plain `ret`; `m_cBusy += 1`, cursor update at 1. The bridge calls it after resuming an accepted local warning, as `TargetedUsageCallback` does inline. |
| `0x17bbc0` | `ClientCommunicationSystem::Handle_Communication__WeenieError` | thiscall `(comm, code)`, `ret 4`; entry `mov eax, [esp+4]; push imm32`. Forwards the code to `HandleFailureEvent`. Hooked (v104). |
| `0x17d960` | `ClientCommunicationSystem::Handle_Communication__WeenieErrorWithString` | thiscall `(comm, code, string)`, `ret 8`; entry `mov eax, [esp+8]; push esi; mov esi, ecx`. `[esp+8]` points at the AC1Legacy `PStringBase<char>` (its text is `*(ptr) + 0x14`); the callee owns and releases the reference, so a detour forwards both words untouched. Hooked (v104). |
| `0x0cbc30` | `gmSalvageUI::IsItemSuitable` | Rejects invalid material/structure/flags and, with `SalvageMultiple` off, a different material group. |
| `0x0cbec0` | `gmSalvageUI::AddItem` | Applies suitability, stages the leaf, fixes the panel material from the first accepted leaf. |
| `0x0cbf70` | `gmSalvageUI::Open` | thiscall `(salvage_ui, tool_iid)`; stores the UST IID at `this+0x608`. Hooked. |
| `0x0cbfd0` | `gmSalvageUI::Close` | thiscall; clears the tool IID. Hooked. |
| `0x0cc090` | `gmSalvageUI::RecvOpen` | Client open notice -> specialized open. |
| `0x0cc0e0` | `gmSalvageUI::AddContainedItems` | Recursive leaf visit in contained-list order. |
| `0x0cc430` | `gmSalvageUI::Salvage` | Collects the ordered staged list and calls `Event_CreateTinkeringTool`. |
| `0x2ac790` | `CM_Inventory::Event_CreateTinkeringTool` | cdecl `bool(tool_iid, PackableList<uint>*)`; serializes game action `0x027d`, the UST IID, and the ordered IID list (salvage-batch submission despite the name). Hooked and called by the bridge. |
| `0x2ad580` | `CM_Inventory::DispatchUI_Recv_SalvageOperationsResultData` | Recognizes event `0x02b4`, unpacks a stack-local 52-byte result, calls the UI handler synchronously, then destroys both embedded lists. |
| `0x1663c0` | `ClientUISystem::Handle_Inventory_Recv_SalvageOperationsResultData` | thiscall `(ui, result*)`; formats the result into retail text. Hooked. |

The bridge builds the submit list on its stack with the client's own list helpers:
list vtable RVA `0x3A4ED0`, insert-tail RVA `0x08BD40` (thiscall `(list, const
uint*)`), flush RVA `0x08BC30`; `{vtable, head, tail, count}`.

### Retail target mode (what UE's target mode mirrors)

The retail client's own functions, by name:

- **Entering:** `ItemHolder_UseObject` first runs
  `ItemHolder_DetermineUseResult`: a container opens, a combat-use item or caster not
  wielded is wielded, an unworn wieldable is wielded, a tinkering tool (ITEM_TYPE
  `0x20000000`, the UST) opens salvaging. Otherwise `ItemUses_IsUseable_Targeted` (the high
  16 bits of `_useability`) sets the targeting source and
  `SetTargetMode(TARGET_MODE_USE_TARGET = 3)` with "Choose a target for the <item>".
  Live values (Re, 2026-09-28): salvage bag `0x00080008`, Handy Healing Kit `0x00220008`,
  UST `0x00000008`.
- **Cursor:** `ClientUISystem_UpdateCursorState` in mode 3: nothing
  under the pointer, a compatible target, an incompatible one
  (`ItemHolder_IsTargetCompatibleWithTargetingObject`: the source's `_targetType` against
  the target's ITEM_TYPE, plus the self-target bit). Mattekar asks the same question
  through the v106 hover query (the inventory mailbox's `target_query_*`, answered by
  `TargetCompatibleWithObject(target, source, 1, 0)`). Live 2026-09-29: a Major Mana Stone is
  compatible with weapons, armour, clothing, jewellery, gems, missile ammo and a wand;
  incompatible with food, pyreals, packs, keys, scrolls, a mana charge and the UST.
- **Picking:** the world's SmartBox mouse-down (`HandleTargetedUseLeftClick`, selection
  unchanged), an item list slot (`UIElement_ItemList_HandleTargetedUseLeftClick`), the paper
  doll's figure (targets the player, `gmPaperDollUI`), a toolbar shortcut (its item) ->
  `ClientUISystem_ExecuteTargetModeForItem` -> `TargetAcquired`.
- **Leaving:** Escape leaves target mode before it clears the selection or opens the menu;
  any mouse press sets `m_bLeaveTargetMode`, applied on the next update.
- **Self-target:** allowed only with `ItemUses_IsUseable_SelfTarget` (healing kits have it);
  `TargetCompatibleWithObject` checks it, so the bridge accepts `target == player`.
- **Mana stone:** the empty stone's drain question (`TargetedUsageConfirmation_ManaStone`,
  `0x166EE0`) reaches UE as the local confirmation, with retail's wording as its text (#1945).

### Rules and traps

- Preserve `ItemHolder::UseObject`'s targeted order: compatibility
  `TargetCompatibleWithObject(target, source, 0, 1)` first, then
  `Event_UseWithTargetEvent(source, target)`. Never invent compatibility or reverse
  the operands.
- **Do not call `Event_UseWithTargetEvent` directly** for a player action: it
  bypasses the retail destruction warning and consumes the source. Writing only the
  selected-object global (`0x471e54`) before `ItemHolder::UseObject(source, 1, 0)` is
  not a native targeting seam either. The production sequence is
  `ClientUISystem::UseObject(ui, source)` then `ItemHolder::TargetAcquired(target)`,
  without writing the selection or targeting-source globals; the full target-mode
  state is in [original-view-target-cursor.md](original-view-target-cursor.md).
- The server's type-5 context is an opaque per-request sequence: echo type and
  context, response 0 or 1.
- **`UseDone` can arrive while the chance dialog is still open** (busy 1 -> 0), so
  the confirmation lifetime is not `m_cBusy` and must be tracked on its own.
  The retail inventory bridge's 30-second timeout starts at the submitted item
  request, not at the later incoming question. A fresh 30 seconds from receipt
  can send the answer after ACE's deadline. Expiry declines a live server chance
  context before discarding it. A stock
  control sent action `0x0275`, type 5, the exact context and response 0 on expiry;
  ACE answered `You chicken out.`, kept both items, and the next use received a new
  context. Discarding the question without replying leaves subsequent uses rejected
  with server error 1167 (`You waited too long to answer the question!`) until
  reconnect. Already-answered questions must not receive a second reply on expiry.
- **Sending `Event_ConfirmationResponse` does not dismiss a retail dialog that was
  already created.** Suppress/translate the notice before the dialog exists, or pair
  the response with `Handle_Character__ConfirmationDone(ui, 5, context)` on the render
  thread.
- The salvage result record: scalar (skill used) `+0x04`, unsuitable-IID list `+0x08`
  (head `+0x0C`, count `+0x14`; node iid `+0`, next `+4`), material list `+0x18`
  (head `+0x1C`, count `+0x24`; node material `+4`, workmanship double `+8`, units
  `+16`, next `+24`), percent return double `+0x28`, augmentation bonus `+0x30`.
  **Copy and bound both lists synchronously inside the handler**; the record is
  destroyed on return. The serializer imposes no visible fixed count.
- ACE always writes zero unsuitable IIDs in `GameEventSalvageOperationsResult` and
  skips unsuitable inputs silently, so a populated unsuitable list cannot occur with
  this server.
- `gmSalvageUI::Open`/`Close` are the only authoritative session edges: a generic
  widget hide can re-show the retained panel without re-entering `Open`, and the
  generic close does not enter `Close`. Report only those specialized events, bind
  local dismissal to the published session generation, and reset on bridge/player
  identity changes. Both entries reach UI widget/session state only (no D3D device,
  swapchain, `Present`, or `EndScene` path), which is the precondition for removing
  their MinHook trampolines under the parked render-thread tail.

## Open work

- Identify proved pre-dispatch facts that deterministically establish an output
  shortfall, so the confirmation can distinguish known loss from ordinary capacity
  uncertainty (neither blocks submission).
- Extend authoritative result correlation only where the generic operation's
  inventory delta cannot classify a proved retail outcome.
