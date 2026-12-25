# UtilityBelt sidecar compatibility allowlist

The x86 Decal sidecar uses these addresses for UtilityBelt 0.2.7's startup
and offline confirmation and vendor fixtures. ADR 0059 section 7 permits
reading the exact instruction slices in the first table from the player's
installed 2015 x86 `acclient.exe`. The addresses are virtual addresses at the
retail base of 0x00400000. The helper checks the opcode and resolves each
direct call to the expected entry. It replaces the operand with a call
to its own managed delegate and restores the operand during shutdown.

| Retail call site | Length | Original entry | Helper startup use |
| --- | --- | --- | --- |
| 0x006A3C25 | 5 | 0x00564E40 | Confirmation request |
| 0x00564E27 | 5 | 0x006AB1D0 | Vendor close |
| 0x00566B3C | 5 | 0x006AB220 | Vendor open |
| 0x005094B7 | 5 | 0x00508E60 | Visible object list update |
| 0x00563C54 | 5 | 0x006A22A0 | Login complete notification |
| 0x00564606 | 5 | 0x0047A200 | Player description received |
| 0x00563BBF | 5 | 0x005475E0 | Log off character |
| 0x00479BB4 | 5 | 0x00479AA0 | UI mode change |

The installed executable's disassembly gives the destinations for the new
entries. `CM_Vendor::SendNotice_OpenVendor` takes four x86 cdecl arguments
in stack order: vendor object ID, vendor profile pointer, item-profile list
pointer and shop mode. It reports success after notifying the registered UI
handlers. The published helper tracks the ID and forwards all four arguments
to the original entry. For the offline fixture, decoded VendorInfo supplies
the ID, and the sidecar's fallback records the notification. This fixture
uses null profile pointers and a mode of zero. Native vendor presentation
will own the profile and shop mode. A close queued by the UI uses a separate
notification from the incoming VendorInfo event.

The patched vendor-close call sits in `ClientUISystem::CloseVendor`, whose only
caller is `gmVendorUI::OnVisibilityChanged` when the shop window hides. A
VendorInfo for a shop already open, which the server sends after every purchase
and sale, or for another vendor, reaches the helper as an open only. The host
must not raise a close for it: UtilityBelt's AutoVendor ends its job on one, and
the job it then restarts waits out a 15 second timeout (#9597).

| Sidecar-owned data VA | Length | Contents |
| --- | --- | --- |
| 0x00439381 | 4 | Minimum display width, written by the helper |
| 0x0043938B | 4 | Minimum display height, written by the helper |
| 0x008379A8 | 8 | `Timer::cur_time`: synchronized seconds from the [native game clock](../wire/game-time.md#decal-clock) |
| 0x008379B0 | 8 | Client uptime: the sidecar's seconds since it mapped the image, written before each radar tick |
| 0x008379E4 | 4 | Client projection pointer |
| 0x00871354 | 4 | Vendor UI projection pointer |
| 0x00844D68 | 4 | `CPhysicsObj::player_object`: the player's physics projection, or null out of world |
| 0x00564E40 | 1 | Readable zero at confirmation fallback |
| 0x006A2030 | 1 | Readable zero at confirmation reply |
| 0x00565630 | 1 | Readable zero at busy-counter fallback |
| 0x006AB1D0 | 1 | Readable zero at vendor-close fallback |
| 0x006AB220 | 1 | Readable zero at vendor-open fallback |
| 0x006A94A0 | 1 | Readable zero at appraisal fallback (`CM_Item::Event_Appraise`) |
| 0x00508E60 | 1 | Readable zero at visible-object fallback (`CObjectMaint::UpdateVisibleObjectList`) |

The process maps zero-filled, data-only pages. A call-site page is writable
for the installed helper's operand stores. Windows denies the helper's
requests for executable protection on this mapping. The resolution page
is also writable. A fallback sharing a call-site page uses that page's
protection. The remaining pages are read-only. The entire reserved client range
is now readable zero-filled data so an unsupported CLR delegate conversion does
not terminate the runtime; see [the delegate boundary](../wire/decal-client-delegates.md).
If the helper restores an unspecified protection after a rejected request,
the guard repairs access only when an approved read or operand store faults.
The confirmation fallback shares a page with the vendor-close call site.
The sidecar restores read access to that page before the CLR tries to create
the fallback delegate. Shutdown restores each opened page's prior protection.
The CLR can construct delegates for the listed fallback addresses. An
execute fault there redirects to the corresponding compiled sidecar
handler. The login, description, logoff and UI mode sites are supplied for
startup registration only. No retail target code is read for any entry.

The helper raises its `RadarUpdate` event from its detour on the visible-object
site (`CObjectMaint::UpdateVisibleObjectList`, thiscall with no stack arguments),
which the retail client runs about once a second. UtilityBelt's dungeon map loads
its landblock on that event (without it the map stays blank), and its inventory
and vendor tools poll on it. While the game state is `In_Game` the sidecar calls
the installed detour once a second from its frame, with `*(0x00842ADC)` as the
receiver; the detour's call on to the original entry redirects to a no-op.

UtilityBelt's plugin core asks the CLR for a delegate to `CM_Item::Event_Appraise`
(`bool __cdecl(uint iid)`, [client-functions.md](client-functions.md)). Creating that
delegate reads the entry's first byte inside the CLR, where a fault ends the
process, so the page is readable before the core starts. An execute fault
there redirects to the [native appraisal request](../wire/native-decal-actions.md).
The fallback returns true when the native transport accepts the request.

## Inventory

UBHelper's `InventoryManager.GetInventory` (UtilityBelt's give, ItemGiver and
other item tools) lists the player's items from client memory, as its
[published source](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/InventoryManager.cs)
reads it. The sidecar projects these structures from the core's inventory
directory (owned objects only) after each inbound message:

| Read | Offset | Contents |
| --- | --- | --- |
| Player physics projection | 0x12C | The player's weenie |
| Weenie | 0x08 | Object ID |
| Weenie | 0x50 | Inventory, or null for an object that holds no items |
| Weenie | 0x54 | `valid`: one while the player holds the object. The helper's move, split and merge calls do nothing without it (#9597) |
| Weenie | 0xA4 | Weenie class ID (UtilityBelt's `getinventorycountbytemplatetype`) |
| Weenie | 0xB4, 0xB8 | Container and wielder IDs |
| Weenie | 0xC4 | Wielded location mask |
| Weenie | 0xC8, 0xCC | Item and container capacity (the player's and each pack's), signed: -1 is unlimited |
| Weenie | 0xF8 | Stack size, zero when the server gave none |
| Weenie | 0xFC | Maximum stack size: UtilityBelt's inventory counts take an item whose maximum is one or less as one, whatever its stack (#8407) |
| Inventory | 0x10, 0x1C | Item list in slot order, and its count |
| Inventory | 0x28, 0x34 | Pack and focus list in slot order, and its count |
| Inventory | 0x40 | Wielded list |
| Item or pack list node | 0x00, 0x08 | Object ID, next node |
| Wielded list node | 0x04, 0x08, 0x10 | Object ID, location mask, next node |

`Weenie(id)` resolves an object through `CObjectMaint::GetWeenieObject`
(VA 0x005088E0; thiscall, with the object ID as its one stack argument; the
[delegate observer](../wire/decal-client-delegates.md) attributes it to UBHelper).
An execute fault there redirects to the projection lookup. It returns the
owned object's weenie, or null for any other ID. A weenie keeps its address
for the character's session, readable after its object leaves the inventory,
because a plugin may keep the pointer. Plugins restart with the next character.

`Weenie.MoveTo`, `StackTo` and `Split` call `CM_Inventory::Event_PutItemInContainer`
(VA 0x006ACC80: item, container, slot), `Event_StackableMerge` (VA 0x006ACDD0:
from, to, amount) and `Event_StackableSplitToContainer` (VA 0x006AD030: stack,
container, slot, amount), all cdecl. The redirects send them as the action
channel's item moves. UtilityBelt's autostack and autocram ask for a whole pack's
worth in one frame, and the session takes one at a time, so the sidecar keeps them
in order and retries a busy one for up to 30 seconds. `Weenie.Delete` calls
`CObjectMaint::DeleteObject` (VA 0x00508FA0; thiscall, the object ID), which only
forgets the client's copy of an item: the redirect does nothing.

`Weenie.GetName` calls `ACCWeenieObject::GetObjectName` (VA 0x0058F510;
thiscall, with the name type and a player-is-backpack flag on the stack) and
reads the result as an ANSI string. UtilityBelt calls it on owned weenies every
frame once they resolve. The redirect returns a projected weenie's name: the
plural name for NAME_PLURAL (1), or for NAME_APPROPRIATE (2) on a stack of more
than one, when the server gave a plural name. Otherwise it returns the name, and
an empty string for any other receiver. With the player-is-backpack flag set,
the player's own weenie reads "Backpack" (UBHelper always passes zero).

UtilityBelt's movement tool (#7191) calls `CObjectMaint::GetObjectA` (VA 0x00508890;
thiscall, the object ID on the stack) and `ACCmdInterp::SetMotion` (VA 0x0058C140;
thiscall, the motion and on/off on the stack) on the interpreter at
`*(*(0x0083DA58) + 0xB8)`. The sidecar publishes a read-only root at 0x0083DA58
whose `+0xB8` names a host-owned token, and redirects both entries
([decal-physics-projection.md](../wire/decal-physics-projection.md#player-motion-state)).

## Options, allegiance, fellowship and tells

The client calls behind `/ub playeroption`, `/ub swearallegiance`, `/ub breakallegiance`,
`/ub fellow` and `/ub professor`, and the `getcharquadprop` expression (#9614). Each raised a
managed error until the sidecar redirected it. The addresses and prototypes are those in the
[published helper](https://gitlab.com/utilitybelt/utilitybelt.helper/). The bool results are
marshalled as 32-bit BOOLs.

| Entry | Calling convention | Arguments | Answer |
| --- | --- | --- | --- |
| 0x005D4AF0 `PlayerModule::GetOption` | thiscall | option | The session's option value |
| 0x005D4F20 `PlayerModule::SetOption` | thiscall | option, on | Sets the option and saves it at once |
| 0x0059B670 `CPlayerModule::SaveToServer` | thiscall | force | Nothing: each set has saved |
| 0x006A80F0, 0x006A78E0 swear and break allegiance | cdecl | target | The raw social action |
| 0x006A7700 create fellowship | cdecl | string pointer, share | The raw social action |
| 0x006A6ED0, 0x006A7070, 0x006A7210 new leader, dismiss, recruit | cdecl | target | The raw social action |
| 0x006A6FA0 openness, 0x006A7140 quit | cdecl | open; disband | The raw social action |
| 0x006A54A0 `Event_TalkDirect` | cdecl | string pointer, target | A tell; the retell target stays |
| 0x0048C3E0 narrow string constructor | thiscall | text | The host's string ([layout](../wire/decal-vtank-fellowship-create.md)) |
| 0x00590C70 `CBaseQualities::InqInt64` | thiscall | property, out value | 1 and the player's value, or 0 |

`UBHelper.Fellow` reads the fellowship from memory: `*(0x0087150C) + 0x10` names it, or null.
The sidecar rebuilds it after each inbound game event from the core's fellowship.

| Read | Offset | Contents |
| --- | --- | --- |
| Fellowship | 0x0C, 0x10 | Member buckets and their count, a power of two (an ID's low bits pick one) |
| Fellowship | 0x14, 0x18, 0x1C | Member count, name string, leader ID |
| Fellowship | 0x20, 0x24, 0x28, 0x2C | Share experience, even split, open, locked (each 0 or 1) |
| Member | 0x00, 0x08, 0x0C, 0x18 | ID, name string, level, share loot |
| Member | 0x1C, 0x28 | Maximum and current health, stamina and mana |
| Member | 0x34 | Next member in the bucket |

UtilityBelt's calls that act on the retail window or its own UI stay unanswered, as there is
nothing here for them to act on: `/ub element`, `/ub getui`, `/ub resolution`, `/ub textures`,
the video patch and the packet capture.

## Jump

The installed UtilityBelt 0.2.7 embeds `UBHelper` in `UBLoader.dll`.
`UBHelper.Core.TurnToHeading` calls the command interpreter before the
plugin starts charging. `UBHelper.Jumper` then hooks the jump power bar, calls
the combat system to start charging, and waits for mode 3 to reach the
requested power. It retries CommenceJump from RadarUpdate while pending.

| Retail call site | Length | Original entry | Jump-time use |
| --- | --- | --- | --- |
| 0x0056B5DC | 5 | 0x006A36D0 | SetPowerbarLevel notice (cdecl, mode and float level) |
| 0x00524F29 | 5 | 0x00529710 | LeaveGround (thiscall, no stack arguments) |
| 0x00524F09 | 5 | 0x005296D0 | HitGround (thiscall, no stack arguments) |

| Direct entry | Calling convention | Arguments |
| --- | --- | --- |
| 0x006B54B0 `CommandInterpreter::TurnToHeading` | thiscall | Interpreter, float heading, run flag |
| 0x0056BCD0 `ClientCombatSystem::CommenceJump` | thiscall | Combat system |
| 0x005288C0 `CMotionInterp::get_max_speed` | thiscall | Motion interpreter, returns run rate times four on the x87 stack |
| 0x00514C60 `CPhysicsObj::set_heading` | thiscall | Player physics, float heading, unused int |
| 0x0056BE50 `ClientCombatSystem::DoJump` | thiscall | Combat system, autonomy flag |

The sidecar supplies a combat-system receiver at `0x0087166C` and reuses the
player's projected movement manager and motion interpreter. At the power
threshold the helper writes the interpreted forward, sidestep and turn
lanes at `+0x4C` through `+0x5C`, sets heading on the player, and calls
`DoJump` with autonomy enabled. The stand-in sends the heading, sampled
power and the helper's launch rates in one native movement request. The
session applies its regular local jump physics and sends the autonomous
`0xF61B` Jump with the resulting velocity and position. Retail's
non-autonomous `0xF7C9` branch is outside this helper's jump path.

The sidecar raises the helper's leave-ground detour once the session accepts
the jump, and its hit-ground detour on native ground contact. The helper
uses those callbacks to raise `JumpStarted` and `JumpComplete` and release
its navigation pause. The retail instruction pages remain data-only.

## Game state

The helper keeps a game state that its client hooks advance, and UtilityBelt's
loader starts the plugin core when it reaches `Entering_Game`. The retail client
with Decal, observed through the test plugin, moves it in this order:
`Character_Select_Screen` by the character list, `Entering_Game` after the enter
request (the core loads as the player description arrives), `PlayerDesc_Received`,
`In_Game` after login completes, and `Logging_Out` at logoff. The sidecar runs no
client, so its compatibility layer derives the same states from the session's
messages (character list, outbound enter, player description, login complete,
logoff) and the managed host sets them through the helper's `GameState` property
between ring records, so the loader sees `Entering_Game` before the player
description.

[Published helper startup](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/Core.cs)
and [vendor callbacks](https://gitlab.com/utilitybelt/utilitybelt.helper/-/blob/308fa7f93e8c7c67c1de94a5c80746e77747a2b4/Vendor.cs).
