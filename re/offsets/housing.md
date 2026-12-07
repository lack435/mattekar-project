# Housing: profile, ownership, payment, hooks, and access

ADR 0038 (`bridge/src/housing_capture.cpp`, `housing_access_policy.h`; hooks and
storage through `object_walk_external.cpp` and `inventory_operation_dispatch.cpp`). Addresses are VAs
(RVA = VA - `0x400000`) in the 2015 client. Do not turn any observation below into a
fixed house-price table.

## Marker profile (`HouseProfile`)

`ClientHousingSystem::Handle_House__Recv_HouseProfile` (VA `0x005867C0`) forwards the
object IID and `HouseProfile` through the Update House Profile notice.
`gmSlumlordUI::RecvNotice_UpdateHouseProfile` (VA `0x004C9C30`, RVA `0x0C9C30`,
hooked) copies it into the panel owner (`m_iidOwner`), refreshes, opens, and registers
a 9.0-unit object-range handler; range exit (hooked at RVA `0x0C88A0`) closes the
interaction and is the only thing that clears the bridge's active bit (never infer
proximity from silence).

ACE sends `GameEventHouseProfile` from `SlumLord.ActOnUse`: when a use of the marker
completes (its move-to chain reaches the use radius), and again after it processes a
maintenance payment (`HandleActionRentHouse`), which is the refresh the bridge reconciles a
payment against. A use needs the move-to, and a closed
house's barrier keeps a non-guest out of the marker's cell (ACE `WeenieObject.CanMoveInto`:
no owner, open, or permission), so that move-to times out after 15 s, the client gets a
`UseDone` with no error, and no profile is sent (live 2026-09-30, #2145: the client sent
`CM_Inventory::Event_UseEvent` and never reached `Handle_House__Recv_HouseProfile`). An
admin test character reaches such a marker with `@mrt` (bypass housing barriers).

`HouseProfile::UnPack` (VA `0x005BCBD0`) reads the version-3 profile: property ID,
owner IID, bitmask, min/max level, min/max Allegiance rank, maintenance-free value,
house type, owner name, purchase `HousePaymentList`, rent `HousePaymentList`. The
`0x4C`-byte object:

- `+0x04` house ID, `+0x08` owner IID, `+0x0C` owner-name `PString`;
- `+0x10` bitmask;
- `+0x14` purchase `HousePaymentList` (head/tail/count at `+0x18/+0x1C/+0x20`);
- `+0x24` maintenance list (head/tail/count at `+0x28/+0x2C/+0x30`);
- `+0x34/+0x38` minimum/maximum level;
- `+0x3C/+0x40` minimum/maximum Allegiance rank;
- `+0x44` maintenance-free value;
- `+0x48` house type (a Cottage is `1`, live 2026-09-30; a Villa is `2`; other values unmapped).

The bridge publishes a new profile generation for every received notice, even with
unchanged values: an explicit marker refresh is the retry boundary after an
indeterminate action.

The house-list help names `Apartment`, `Cottage`, `Villa`, and `Mansion`. The Buy
handler skips the landscape-house 30-day confirmation when `_type == 4` (probably
Apartment; unconfirmed, do not publish that mapping).

## Payment rows

`HousePayment::UnPack` (VA `0x005BBC00`) reads `num` (required), `paid` (staged in the
local panel copy), `wcid`, `name`, `pname`. A payment node is `0x20` bytes: WCID
`+0x04`, required `+0x08`, paid `+0x0C`, singular/plural `PString` buffer pointers
`+0x10`/`+0x14` (text at buffer `+0x14`), next/previous `+0x18`/`+0x1C`. Walkers bound
the count, validate every node/string range, require consistent previous/tail links,
reject cycles or duplicates, and copy strings into fixed POD storage under SEH.

- `HousePaymentList::NeedsMore` / `AttemptToPay` match items by WCID;
  `ACCWeenieObject::GetHousePayment` (VA `0x0058DDB0`) contributes the stack size (one
  for a zero-sized item).
- `HouseSystem::IsTradeNote` (VA `0x005BC3A0`) returns a note's Pyreal denomination.
  `HousePayment::PayWithTradeNote` admits only a positive denomination no larger than
  the remainder and credits `min(note_stack_count, floor(remaining / denomination))`
  whole notes; loose Pyreals fill any remainder. An overlarge note is not accepted as
  change.
- The inventory snapshot's `base_value` is the total stack value, so a note's
  denomination is `base_value / stack_size` only when the division is exact.
- The retail drop handler (`gmSlumlordUI::AcceptDragObject`, VA `0x004C93B0`) first
  asks `DragItemAcceptable`, which only checks `NeedsMore` for the item's WCID. When the
  player's split size (`ItemHolder_GetObjectSplitSize`) is the whole stack, it adds the
  whole stack to the payment list; only a smaller chosen split splits the stack in place
  into the pack (with a notice) and adds nothing. `Cannot split the stack for dwelling
  costs` shows only when that split fails. The wire carries item IIDs only, and the server
  (ACE `HousePayment`) consumes exactly the remainder from a larger coin stack, for both
  Buy and Rent; there is no footer hint about the change.

## Owned property (`HouseData`)

`ClientHousingSystem::Handle_House__Recv_HouseData` (VA `0x00586800`) forwards
`HouseData` through the Update House Data notice; `HouseData::UnPack` is VA
`0x005BC6C0`. The `0x7C`-byte object:

- `+0x04` purchase time (Unix seconds) and `+0x08` rent/maintenance time (meaning
  unresolved; label neutrally);
- `+0x0C` purchase list (`+0x10` head, `+0x14` tail, `+0x18` count);
- `+0x1C` rent list (`+0x20` head, `+0x24` tail, `+0x28` count);
- `+0x2C` `Position` vtable, `+0x30` cell ID, frame through `+0x73`;
- `+0x68/+0x6C/+0x70` position origin floats;
- `+0x74` house type;
- `+0x78` maintenance-free value (keep raw: `1` coexists with a payable maintenance
  list, so it is not a boolean policy).

The retail House panel derives purchase/rent text, timestamps, coordinates,
paid/unpaid warnings, and purchase-wait messaging from it; a null `HouseData` is the
no-house state. The purchase timestamp for the 30-day wait is also player quality
integer `199` (agreement with `HouseData` unverified).

### Publication points

- **Owned:** copy `HouseData` at `CM_House_SendNotice_UpdateHouseData` (VA
  `0x006AC070`, RVA `0x2AC070`), after unpack while the payload is valid.
- **No house** is a distinct server response (ACE `GameEventHouseStatus`, opcode
  `0x0226`), dispatched through `CM_House_DispatchUI_Recv_HouseStatus` (VA
  `0x006AB280`); hooking it records a valid snapshot with `has_house=false`.
- While the player IID is zero the bridge keeps the capture but publishes invalid; a
  capture during that gap is attributed to the next nonzero player (HouseData has no
  owner IID; the query is issued for the character entering world).
- **Traps:** calling `CM_House_Event_QueryHouse` from a foreign (non-client) thread
  crashed the client; MinHooking the tiny receive handler at VA `0x00586800` can
  freeze or crash (use the notice sender); `gmHouseUI::m_pHouseData` (`+0x5FC`) is
  exact but heap scans find stale UI instances, so it is not a publication source.
- Natural login queries early. After a hot injection the bridge issues
  `CM_House_Event_QueryHouse` (VA `0x006AB960`) and
  `CM_House_Event_RequestFullGuestList_Event` (VA `0x006ABCD0`) from the client
  thread, then re-queries every 60 s while in world; failed dispatch retries back off
  from 1 s to 60 s.
- Abandon -> reconnect publishes no-house; repurchase publishes the owned house
  immediately with maintenance progress reset.

## Buy and maintenance

- `gmSlumlordUI::RefreshHouse` (VA `0x004C9710`) renders lists and owner. The panel
  stages only eligible player-owned items and enables Buy only when
  `HouseProfile::IsPaidInFull(Buy_House)` for an unowned profile.
- Buy: for `_type != 4`, `MakeBuyHouseConfirmationDialog` (VA `0x004C9CA0`) shows the
  30-day warning; `_type == 4` calls `MakePayment` directly (prompt vs no prompt, not
  two prompts). `gmSlumlordUI::MakePayment` (VA `0x004C9530`) gathers staged IIDs and
  calls `CM_House::Event_BuyHouse` (VA `0x006AB600`).
- Maintenance: selecting it switches the operation to `Rent_House` and the `_rent`
  list. `UpdateButtons` enables it when at least one rent item is staged (partial
  payment is a native path); `MakePayment` calls `CM_House::Event_RentHouse` (VA
  `0x006ABBE0`). A non-owner payer gets an extra "someone else's house" confirmation;
  ACE accepts the payment from anyone (live 2026-09-30, #2083: a non-guest paid 500 of
  a Cottage's 30,000-pyreal maintenance and the next profile showed it).
  Retail chat reports `Maintenance partially paid.` / `Maintenance paid.`; neither
  literal is built by the client, so never parse chat for success.
- Both events take the marker IID plus a client `PackableList<unsigned long>` of exact
  inventory IIDs, built with the client's `InsertTail` (VA `0x0048BD40`) and `Flush`
  (VA `0x0048BC30`) on list vtable VA `0x007A4ED0`; reject any IID `GetWeenie` (VA
  `0x005583F0`) cannot resolve. The server consumes only the accepted portion of a
  stack.
- `gmSlumlordUI_RecvNotice_FailedHouseTransaction(gmSlumlordUI*, uint)` (VA
  `0x004C8BB0`, `__thiscall`, one stack argument) re-queries the marker; it produces a
  failed terminal.
- Result contract: one snapshot-bound Buy or Maintenance mailbox terminal. Dispatch is
  not success: Buy reconciles when a newer profile names the player as owner,
  Maintenance when a newer profile advances a paid row; 15 s without either is
  indeterminate (e.g. paying an already-full period). Retry is blocked until another
  profile notice advances the generation. A bridge reinjection reconstructs an
  indeterminate terminal for a retained request.

## Hooks and storage (external-container boundary)

- Retail uses `gmExternalContainerUI` for a hook: `SetGroundObject` (VA `0x004CC7C0`)
  makes the hook the active root ([external-container.md](external-container.md)).
- `gmExternalContainerUI::DragItemAcceptable` (VA `0x004CC750`) calls
  `ItemHolder_CheckHookStatus` (VA `0x00587CC0`), a **three-argument `__cdecl`**
  `(item, hook, reason*)` with plain `ret` exits; treating it as `__thiscall` corrupts
  the caller's stack. It checks the hook's `_hook_type`, `_hook_item_types`,
  `_house_owner_iid` against the item's `_hook_type` and item type; placement can
  report `That item cannot be placed on the hook.`
- `ACCWeenieObject` hook fields: owner `+0x114`, hook type `+0x120`, allowed item types
  `+0x124`. `ACCWeenieObject::IsHook` (VA `0x0058D490`) is exactly `_hook_type != 0 &&
  _hook_item_types != TYPE_SELF` (`TYPE_SELF` = 0); the hot world walk reads the
  predicate directly, the per-interaction classifier calls it.
- `ACCWeenieObject::IsStorage` (VA `0x0058DA10`, RVA `0x18DA10`) identifies housing
  storage roots (e.g. basement chests with item capacity 26, container capacity 1)
  and is false for floor/wall/ceiling hooks. Use it, not names or a WCID table.
- Deposit to storage or hook reuses `UIAttemptPutInContainer` (VA `0x0058E4B0`)
  through the serialized inventory operation: bind the active external session, root,
  generation, exact free ordinal, and item/container namespace; reconcile when both
  snapshots advance and the IID moves into that root and ordinal. Hook placement first
  calls `ItemHolder_CheckHookStatus` and maps its reason; retail auto-closes the hook
  after a successful placement.
- Hook world state: empty and occupied hooks both usually have a null `ObjInventory`;
  retail marks an empty hook ETHEREAL and clears that bit when occupied. `IsHook`, the
  owner at `+0x114`, and the physics state give hook / owned / empty classification
  without names or setup IDs.
- `CM_House_Event_SetHooksVisibility` (VA `0x006ABD60`) is `__cdecl(bool)`, sends
  opcode `0x0266`; Hide sets NODRAW on the player's empty hooks only.

## Command surface, access, and abandonment

`ClientCommunicationSystem::HelpHouse` (VA `0x0057A8A0`) lists the command surface
(abandon; boot one/all; named/allegiance/remove-all/list guests; named/allegiance/
remove-all storage; house and allegiance recalls; open/close; hook visibility;
available listing, including the `mansion_recall`/`alleg_recall` aliases and the
`available` handoff to `@hslist`). The parsers call typed `CM_House_Event_*`
functions; prefer those over raw chat strings. Typed entry points the bridge calls:

| Action | VA (RVA) |
|---|---|
| public open/close | `0x006ABE30` (`0x2ABE30`) |
| allegiance guest / storage | `0x006AB7C0` / `0x006AB890` |
| named guest add / remove / storage | `0x006AC1C0` / `0x006AC440` / `0x006AC340` |
| personal-house recall / allegiance-residence recall | `0x006ABF00` / `0x006ABF90` |
| remove all named guests (no args) | `0x006ABAC0` (`0x2ABAC0`) |
| remove all named storage permissions (no args) | `0x006ABB50` (`0x2ABB50`) |
| abandon | `0x006AB450` (`0x2AB450`) |
| request full guest list | `0x006ABCD0` (`0x2ABCD0`) |
| boot one player by name (`bool __cdecl(AC1Legacy::PStringBase<char>*)`, opcode `0x024A`) | `0x006AC280` (`0x2AC280`) |
| boot everyone (`bool __cdecl(void)`, opcode `0x025F`) | `0x006AB570` (`0x2AB570`) |

Named operations take an `AC1Legacy::PStringBase<char>` built at VA `0x0048C3E0` and
released with the legacy destructor at VA `0x005ABB30` (`bridge/src/legacy_pstring.h`,
#2170). VA `0x004011B0` is the nonlegacy `PStringBase<T>` destructor; on a legacy string it
decrements the wrong word and leaks the string (#2147).

- **Access state (HAR):** `CM_House_DispatchUI_Recv_UpdateHAR` (VA `0x006AB2E0`, RVA
  `0x2AB2E0`) receives server event `0x0257`, version `0x10000002`: restriction
  bitmask, monarch IID, packable hash-table header, named guest rows, roommate IID
  tail. Bit 0 = public-open, bit 1 = allegiance property access, bit 2 = allegiance
  storage; the guest-row integer is the named storage flag. `String16L` = LE 16-bit
  byte length + CP1252 bytes, padded (length + prefix) to four bytes. The parser
  publishes at most 64 named guests while consuming the declared table, records
  overflow, validates the roommate tail, and requires exact packet consumption.
- Access mutations succeed only when a newer HAR generation matches the request
  (bit or named row); bulk removals when a newer HAR shows zero named guests / zero
  storage flags. Native acceptance alone is never success. A correlated House Action
  Failed notice terminates early.
- **Refusal:** after dispatching an access mutation the bridge sends its own
  `RequestFullGuestList`. ACE handles the mutation and the query in order on the
  session (`GameActionHouseAddPermanentGuest`, `GameActionHouseRequestFullGuestList`),
  but in order is not after the change. Every access mutation (`Player_House.cs`
  `HandleActionAddGuest`/`RemoveGuest`/`ModifyStorage`/`SetOpenStatus`/allegiance) acts on
  `GetHouse()`, which, while the house's landblock is not loaded, is a fresh
  `House.Load` from the database; `House.AddGuest`/`ModifyGuest`/`RemoveGuest` then only
  queue the save (`SaveBiotaToDatabase` -> `SerializedShardDatabase.SaveBiota` adds a
  task to its queue), and the reply to the query is built from another fresh load
  (`HandleActionGuestList` -> `GetHouse()` -> `GameEventUpdateHAR`). So that reply can
  still show the state before a change the game made (live 2026-09-30, #2142: a guest
  add, a storage grant and a remove each answered unchanged, the chat confirming each).
  With the landblock loaded (someone on the property) the live object changes at once.
  A refusal never mutates the house and answers synchronously: a plain chat line
  (`<name> not found` from the in-memory `PlayerManager.FindByName`, `<name> is already on
  your guest list.` for an account-mate too, the list full, yourself) or WeenieError
  `YouAreNotInAllegiance` (`0x0414`) for either allegiance setting, grant or revoke. So an
  unchanged reply only starts a short re-query window: the bridge asks again 0.5 s, 1 s
  and 2 s after each unchanged answer (three re-queries), succeeds as soon as any HAR
  reconciles, and fails the action with `AC_HOUSING_ACTION_ERROR_NATIVE_FAILED` only when
  every answer stayed unchanged (about 4 s), well before the 15 s deadline. A re-query
  the client will not send leaves the action to the deadline. Known limit: most refusals
  have no structured signal (a bad name is only a chat line), so the window is a bound,
  not proof; ACE's save queue is one worker, and a save held up behind a backlog longer
  than the window would read as a refusal (the list still corrects on the next reply).
  The re-queries also bring a made change into the list within a round trip or two,
  instead of at the 60 s poll. The ordering and the save queue are ACE behaviour; GDLE is
  unverified.
- **Quiet dump:** on every HAR the client runs `HAR_Dump` and prints the list as a
  type-0 line (`Guests: ...`, retail `ClientHousingSystem_Handle_House_Recv_UpdateHAR`).
  The bridge counts its own outstanding queries (the 60 s poll, the post-action query
  and its re-queries; the server answers in order) and wraps the original handler in
  `AcBridge_BeginQuietSystemText` for a reply to one of them, so only a player-typed
  guest list reaches Chat (live 2026-09-30: `/house guest list` typed in Mattekar chat
  shows it; `@house guest list` typed there reached ACE, which answered "Unknown
  command: house"). A bridge query left unanswered for 10 s is forgotten; for 60 s after that
  no reply ordinal is trusted (a late reply would shift the count), so a refusal then
  waits for the deadline. A post-action reply that did not parse never counts as a
  refusal either. Known gap: a player-typed list whose reply is still in flight when a UI
  action dispatches is taken for the bridge's (quiet) and, showing the old state, costs
  one re-query (the bridge's own reply then shows in chat); the client does not mark who
  sent a query.
- **Abandonment:** the first `@house abandon` confirmation warns that hook/storage
  items stay with the property; its callback
  `ClientCommunicationSystem_HouseAbandonDialogCallback_First` (VA `0x00580F50`) opens
  `Are you absolutely certain...`, whose callback (VA `0x0057CC60`) calls
  `CM_House_Event_AbandonHouse` only on another yes. The bridge binds abandonment to
  the owned-house generation and confirms only on a newer explicit no-house snapshot.
- Recall dispatch is native; the server can reject during its recall cooldown.
- **Boot** (`/house boot <name>`, `/house boot -all`; retail
  `ClientCommunicationSystem_DoHouseBoot`, VA `0x0057A740`, asks no confirmation): both
  entry points share their siblings' prologues (`83 EC 0C 53 56 57 E8 ...`). Live-probed
  2026-10-01 (#2115, observe-only Frida hooks, +Rethree owning a house): typed
  `/house boot -all` ran `0x006AB570` and returned 1, and the server answered
  `There is no one else on your property.`; `/house boot Nobodyhere` ran `0x006AC280` with
  the name at `[[arg0]]+0x14`, returned 1, and the server answered `Nobodyhere is not
  online.` ACE (`Player_House.cs`
  `HandleActionBoot`) teleports any online player on the property, guest or not and the
  owner included, to the house's boot spot and never changes the guest list; its replies
  are chat lines only (`Booted <name> from your house.`, `<name> is not online.`, `<name>
  is not on your property.`, `There is no one [else ]on your property.`), so the bridge
  ends a boot on the client's acceptance, as a recall. GDLE is unverified.

## Open live proof

- House type values other than Villa `2`, including the Apartment type and its Buy
  warning bypass; an available Apartment profile.
- Formatted timestamps, prepayment lockout, purchase-wait quality `199`, and the
  maintenance period-roll boundary.
- Purchase rejection, range exit, exact stack splitting, partial Writ and mixed Trade
  Note maintenance, and publication/notice correlation.
- Recall arrival (personal and allegiance); abandonment loss scope for hook/storage
  contents and access.
- Server-owned level, rank, ownership, or cooldown rejections not represented by the
  panel's local Buy-enabled state; hook permission failures and restriction-database
  rejections only if a concrete player path needs them.
