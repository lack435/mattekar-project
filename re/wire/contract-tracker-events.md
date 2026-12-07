# Contract tracker events

These are inbound [GameEvents](physics-messages.md#0xf7b0-gameevent-envelope).
Offsets start after the 16-byte envelope. All fields are little-endian.

## Tracker row (28 bytes)

`CContractTracker::UnPack` (0x59A1E0) copies the five fields below and advances
exactly 28 bytes. It copies both double words as-is, with no alignment gap.

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Tracker version. The reader does not branch on it. |
| 4 | u32 | Contract ID |
| 8 | u32 | Contract stage |
| 12 | f64 | Time when done |
| 20 | f64 | Time when it repeats |

The player's retail table also stores a local receipt time, set by
`CPlayerSystem::UpdateContractTrackerTable` (0x55FE30) and
`CPlayerSystem::UpdateContractTracker` (0x55FF00). That time and the contract
catalog's descriptions and goals are outside the wire row.

## 0x0314 -- SendClientContractTrackerTable

The dispatcher (0x6A6C30) constructs a tracker table and calls the common
packed-object wrapper (0x5D2040). The wrapper works through the table's virtual
hash reader (0x4986F0), which reads this layout.

| Offset | Type | Field |
|---|---|---|
| 0 | u16 | Entry count |
| 2 | u16 | Bucket count |
| 4 | repeated | u32 hash key, then one 28-byte tracker row |

There are no bucket records or padding. Zero buckets are valid for an empty
table. A populated table needs at least one bucket. The retail hash rejects a
duplicate key, and the dispatcher ignores the reader's return value and can
hand a partial table to the UI. The core rejects partial tables and requires
each key to match its row's contract ID. Retail uses the embedded ID when it
rebuilds the player's table. Every valid table replaces that player's previous
table, including when the incoming table is empty.

The tested ACE shard omitted this event when the player had no tracked
contracts at login. The core can observe individual updates before it has a
table. Until a table arrives, its known rows do not certify the full table.

## 0x0315 -- SendClientContractTracker

The dispatcher (0x6A6750) reads a row and two full words. Its UI handler
(0x5654F0) treats each flag as true for any nonzero value.

| Offset | Type | Field |
|---|---|---|
| 0 | row | Tracker row |
| 28 | u32 | Remove flag |
| 32 | u32 | Display flag |

An update for an existing ID changes its stage and both times while keeping its
original version. With the remove flag set, retail removes an existing row
instead (0x55F960). For an absent ID, retail inserts the row even if the remove
flag is set. The display flag requests a UI notification independent of the
table update. The core retains both flag words and projects the tracked rows.

Retail reads the two flags regardless of whether row unpack succeeded. The core
rejects truncation of the row or either flag. Both core decoders clear their
outputs on failure and ignore trailing bytes.
The core also rejects the reserved zero contract ID in either table or update
rows, so it cannot publish an unnamed row that Abandon cannot address.

## 0x0316 -- AbandonContract (outbound)

`CM_Social::Event_AbandonContract` (0x6A6450) sends an ordered game action
(`0xF7B1`, sequence, `0x0316`) followed by one u32, the contract ID. Retail's
Contracts tab sends it at the Abandon click with no confirmation and removes
nothing locally: the server's `0x0315` with the remove flag takes the row away.
The core encodes it as `EncodeAbandonContract` (`AcContractTable.h`).

## The native session's table

The native session keeps the trackers in its shadow state and stamps each row it
receives (every row of a `0x0314`, the one row of a `0x0315`) with the time it
arrived, as retail's local receipt time; it publishes them with that time on its
synchronised game clock (`FAcNativeSession::CopyContracts`). The reader turns them
into a journal snapshot named from the portal's contract table (`0x0E00001D`), so
the Remastered journal and Original View's Contracts tab read the same rows on both
backends. The snapshot is complete only once the login's `0x0314` has arrived:
`0x0315` rows seen before it publish as a partial list, as above.

Both journal presentations display those known rows immediately and allow Abandon
for a known row in the current player/session epoch. Displaying or removing one
known row does not certify completeness; the snapshot's complete flag stays false
until `0x0314` arrives. Invalid snapshots and another player's rows remain unavailable.

The two countdowns are independent: stage 3 uses `TimeWhenRepeats` in its status
(`Done (<duration> to Repeat)`, then `Available`), while a catalog-defined timed
quest uses `TimeWhenDone` in its Timed detail. Both durations are relative to the
row's receipt time. Remastered subtracts the receipt age at the snapshot's game
time, then ages from the same snapshot-clock basis as its active quest timers.
Its list and selected detail refresh even when no new tracker arrives.
