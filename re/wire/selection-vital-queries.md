# Selected-object health and item mana

Both requests are ordered game actions on queue 3. The F7B1 envelope contains
the normal action sequence, followed by the action type and one u32 object ID.
QueryHealth is 0x01BF. QueryItemMana is 0x0263. Object ID zero stops that query.

QueryHealthResponse is event 0x01C0, followed by a u32 target ID and f32 health
fraction. QueryItemManaResponse is event 0x0264, followed by a u32 item ID,
f32 mana fraction, and i32 success word. Any nonzero success word means success.
The existing routine callback readers accept wrapped F7B0 events and bare
event messages. The response has no object-instance or request-generation field.

The retail toolbar handles selection as follows. A stack larger than one uses
its stack controls. Otherwise a player, pet, or attackable target requests
health. A plain item owned by the player requests item mana. A query of the
previous meter is stopped when the selected object changes. A failed mana
response for the selected item stops item-mana queries.

The relevant retail boundaries are gmToolbarUI::HandleSelectionChanged
(0x4C0010), CM_Combat::Event_QueryHealth (0x6AAAA0), and
CM_Item::Event_QueryItemMana (0x6A9570). Response dispatches are
CM_Combat::DispatchUI_QueryHealthResponse (0x6AA900) and
CM_Item::DispatchUI_QueryItemManaResponse (0x6A9430).

## Native state

Selection changes immediately invalidate published fractions. The native state
reevaluates eligibility after accepted object, ownership and stack updates.
An object-instance change also invalidates values and restarts its query.
The transport thread sends pending stops before starting a replacement query,
using the session's action sequence. It sends each transition once.

The retail client asks for health once per selection. Later servers then send
0x01C0 again about every five seconds while the target stays selected. A
classic GDL server (February 2005 rules) only answers queries, so on its rule
profile the health query repeats every five seconds
while the target can be attacked and lives
(`FClientRuleProfile::HealthQueryInterval`).

A response is accepted only for the current selected ID and its active query.
Wrapped replies must address the current player. Finite fractions are clamped
to [0,1]. A non-finite health response invalidates that meter. A successful
mana response with a non-finite fraction publishes zero, following the shared
mana projection rule. A failed mana response
clears its validity and schedules QueryItemMana(0), with a retry allowed after
a new selection or eligibility change. Replies for former targets have no
effect. The wire cannot distinguish an old response for an ID selected again
after a later request for that same ID.

Health is published through the native selection's existing health fields.
Item mana uses the shared AcSelectionMana fields agreed with the bridge
toolbar. Its valid flag is cleared on failure or selection change, and the
consumer requires the published item ID to match the selected ID.

## Decal typed QueryHealthResponse

The installed Decal 2.9.8.3 schema exposes inbound `F7B0/01C0` as five fields
in wire order. The `character`, `sequence`, and `event` DWORDs are at offsets
4, 8, and 12. `object` is the DWORD IID at offset 16 and returns `VT_I4` with
all bits preserved. `health` is the raw f32 fraction at offset 20 and returns
`VT_R4`. `RawValue` exposes the four bytes of each field.

Seventeen retained generated stock responses used the 24-byte envelope.
An offline x86 replay through the installed Adapter confirmed a high-bit
object IID and health fractions 0, 0.625, and 1. The Adapter's
`Value<double>("health")` widened each single-precision field to a double. A
packet ending before `health` was rejected. Native keeps truncations raw-only.

UtilityBelt [HealthTracker](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/HealthTracker.cs#L140-147)
reads `event`, `object`, and `health` to update the indicated object's health.
The typed projection uses the unitless fraction carried by the message.
