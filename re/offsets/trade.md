# Secure trade (ClientTradeSystem)

Issue #3019, protocol v144. Retail's player-to-player trade is one client system: `ClientTradeSystem` owns
one `Trade` holding both lists and both acceptance flags, and the server's trade events keep it current
and drive retail's own trade window (`gmSecureTradeUI`). The bridge publishes the session and sends UE's
requests through `ClientTradeSystem`'s own calls (`bridge/src/trade_capture.cpp`). 2015 client, no ASLR;
addresses are VAs (RVA = VA - 0x400000). "Live" means read or called in a running client on 2026-10-12;
"disk" means disassembled from `acclient.exe` in that session; "static" means read from the client's code
without running it, which `re/chorizite/inventory-trade.md` agrees with.

## ClientTradeSystem

- The singleton is the global **0x0087174C** (live). The constructor 0x56EB10 stores `this` there, and
  `ClientTradeSystem::GetTradeSystem` 0x56E6B0 is `A1 4C 17 87 00 C3` (`mov eax, [0x87174C]; ret`; live).
- vtable 0x7D0D0C (live).

| Offset | Field |
|---|---|
| 0x10 | `Trade* m_pTrade` (live: vtable 0x7E83A8) |
| 0x14 | `m_iidTradeInitiator` (static; RegisterTrade writes it before the partner) |
| 0x18 | `m_iidTradePartner`; 0 = no trade open (static, and retail's own UI reads it at +0x18; live) |
| 0x1C / 0x20 | `attemptTradeToPlayerID` / `attemptTradeObjectID` (an item queued until RegisterTrade) |

**Use +0x18 to tell whether a trade is open, never the Trade.** On close (`Handle_Trade_Recv_CloseTrade`)
the client runs `Trade::Reset`, which empties the lists and clears both acceptance flags, and zeroes
+0x14/+0x18. The Trade's own partner, status and initiator stay as they were: live, with no trade open,
it still read partner 0x50000016, status 2 (Open), initiator 1.

## Trade (0x40 bytes)

| Offset | Field |
|---|---|
| 0x00 | vtable 0x7E83A8 (live) |
| 0x04 | `_self_list`: `PackableList<ContentProfile>` `{vtable 0x7CD418, head, tail, count}` (live) |
| 0x14 | `_partner_list`, same layout (live) |
| 0x24 | `_partner` (stale after a close) |
| 0x28 | `_stamp` (double) |
| 0x30 | `_status`: 1 pending, 2 open, 4 waiting to close (stale after a close) |
| 0x34 | `_initiator` |
| 0x38 | `_accepted`: you accepted |
| 0x3C | `_p_accepted`: your partner accepted |

List node (static; walked live 2026-10-12 with items on both lists): `{ContentProfile {vtable, m_iid
+0x04, m_uContainerProperties +0x08}, next +0x0C, prev +0x10}`. A nonzero container property marks a
container; the slot is the list position. `Trade::AddItem` caps a list at 0x1A0A entries. The list order is
the client's, not the order items went in: with a helm added at slot 0 and then a stack at slot 1, the
stack walked first.

## Server events (game events, `CM_Trade::DispatchUI_Recv_*`)

| Event | Opcode | Handler | Effect |
|---|---|---|---|
| RegisterTrade(initiator, partner, stamp) | 0x1FD | 0x56EE00 | sets +0x14/+0x18, `Trade::Register`; retail's window shows itself. `ret 0x10` (the stamp is a double; live). The bridge detours it to count trades: a close and reopen with the same partner between two polls is still a new session |
| OpenTrade | 0x1FE | 0x56E6E0 | notice only (ACE never sends it) |
| CloseTrade(reason) | 0x1FF | 0x56EBE0 | "The trade has been cancelled." (chat 0x1A); `Trade::Reset`; +0x14/+0x18 = 0 |
| AddToTrade(iid, side, slot) | 0x200 | 0x56EF90 | side 1 your list, 2 the partner's. Leaves both acceptance flags set, though the server voided them (retail's window un-marks them itself); the bridge detours it and clears both |
| RemoveFromTrade(iid, side) | 0x201 | 0x56E9B0 | removes it |
| AcceptTrade(who) | 0x202 | 0x56E9F0 | who 0 clears yours; you sets `_accepted`; else `_p_accepted` |
| DeclineTrade(who) | 0x203 | 0x56EA90 | clears that side's flag |
| ResetTrade | 0x205 | 0x56E700 | `Trade::Reset` |
| TradeFailure(iid, reason) | 0x207 | 0x56E740 | removes the item from your list. ACE sends it only for a refused add, after voiding both acceptances; the bridge detours it and clears both |
| ClearTradeAcceptance | 0x208 | 0x56E770 | notice only; retail's window resets its state. The Trade's `_accepted`/`_p_accepted` stay set (live: both read 1 after the server cleared them), so the bridge detours it and clears both |

**Acceptances.** ACE voids both acceptances at the top of `HandleActionAddToTrade`, whichever side adds and whether or not the add then fails, and sends no ClearTradeAcceptance for it (only its combat and failed-transfer paths send that). Retail's window un-marks both on every AddToTrade (`gmSecureTradeUI::AddMyItem`/`AddPartnerItem`: trade button and the partner's indicator back to not accepted); the Trade's `_accepted`/`_p_accepted` stay set. A partner's refused add voids yours with no message to you at all (a server gap retail shares).

ACE (`Player_Trade.cs`): an open request is ignored silently unless the target is an online player; it
refuses with WeenieError 0x44C (the target ignores trade requests), 0x44F (either side is already
trading) or 0x455 (either side is not in peace mode), then moves the initiator to the partner (0x44E when
it cannot) and sends RegisterTrade to both. There is no question first. Adding an item clears both
acceptances. When both accept, the items move after 0.5 s, both get 0x529 (trade complete) and then
ResetTrade, and the window stays open. Entering combat closes the trade (reason 2).

## Calls (all __thiscall on the ClientTradeSystem, callee cleans; disk, prologues live)

| Call | VA | Prologue | Notes |
|---|---|---|---|
| `AddItemToSelfTradeList(iid, slot)` | 0x56E780 | `8B 44 24 08 8B 4C 24 04` | ret 8; sends AddToTrade (0x1F8). The slot is retail's list position |
| `AcceptTrade()` | 0x56E7A0 | `8B 41 10 C7 40 38 01 00` | sets `_accepted`, sends AcceptTrade (0x1FA) with the packed Trade (ACE ignores the body) |
| `DeclineTrade()` | 0x56E7C0 | `8B 41 10 C7 40 38 00 00` | clears `_accepted`, sends DeclineTrade (0x1FB) |
| `ResetTrade()` | 0x56E7D0 | `E9 5B FB 13 00` | `jmp` to `CM_Trade::Event_ResetTrade` 0x6AE330 (0x204) |
| `CloseTradeNegotiations()` | 0x56E7E0 | `E9 5B F9 13 00` | `jmp` to `CM_Trade::Event_CloseTradeNegotiations` 0x6AE140 (0x1F7) |
| `AttemptToOpenTradeNegotiations(target)` | 0x56EC90 | `81 EC 94 00 00 00 E8 75` | ret 4, bool in al. Outside peace mode it says "You need to be in peace mode to trade." and returns false; else sends OpenTradeNegotiations (0x1F6). Called live toward an NPC: sent, and ACE ignored it |
| `AttemptToTradeItem(player, item)` | 0x56ED30 | `81 EC 94 00 00 00 53 8B` | ret 8; retail's drag of an item onto a player. Not used by the bridge |
| `Handle_Trade_Recv_ClearTradeAcceptance()` | 0x56E770 | `E8 FB FC 13 00 33 C0 C3` | `call CM_Trade::SendNotice_ClearTradeAcceptance` 0x6AE470; `xor eax, eax`; `ret` (live). Detoured by the bridge, which clears the Trade's flags first |
| `ACCWeenieObject::IsOwnedByPlayer()` | 0x58DF90 | `A1 58 DA 83 00 8B 80 F4` | the item-is-yours test retail's trade uses |

There is no request to take one item back: retail's window offers only Clear (ResetTrade), which
empties both lists.

**Retail's window stays up when the trade closes.** On CloseTrade its `RecvNotice_CloseTrade` resets the window
(both lists emptied) but does not hide it; only hiding the window (the player's close) calls
`CloseTradeNegotiations` (static). An item dragged at it as the other side cancels lands on the window, not in the
world, where it would drop to the ground. Mattekar's Trade window keeps the same rule.

**Retail's window stays in step with direct calls.** On the server's AddToTrade echo its
`RecvNotice_AddItemToTrade` 0x4CB0F0 runs `gmSecureTradeUI::AddMyItem`, which marks the item as traded
(`ACCWeenieObject::SetTradeState(1)`) and inserts it if it is not already listed, the same bookkeeping a
drag into the window does before it sends. Its accept button compares its list counts with the
ClientTradeSystem's before calling `AcceptTrade` (else it sends an empty, out-of-sync accept); the bridge
calls `AcceptTrade` directly, and the server's echo then updates the window's button.

## Proved live (2026-10-12, +Re with +Rethree and +Itsame, through the Mattekar Trade window)

- The target frame's Trade opened the trade (RegisterTrade; partner and name published, initiator set).
- An Inventory double-click added an item (AddItemToSelfTradeList); two items, a stack of 99 among them,
  walked as published nodes with names, icons and stack sizes.
- The partner's item arrived on the partner list, then their acceptance (`_p_accepted`) 0.6 s later.
- Accept from the window set `_accepted`; with both set the server moved the items at once and reset the
  trade (both lists empty, both flags clear, still open), and the item each side gave changed owner. Between the move
  and the reset the lists still hold the moved items while their objects are already gone from the client, so a walk
  then finds no weenie for them (published bare: id only); the Trade domain keeps their earlier look.
- A close from the window (CloseTradeNegotiations) ended it; so did the server's distance check, twice,
  when the partner moved away (the client printed "The trade has been cancelled." with no WeenieError).

Not proved live: a trade refused by the server (attuned item, full pack) and a list past 128 items.
