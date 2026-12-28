# Fellowship presentation on the retail backend

The [social-events layout](social-events.md#fellowship-profile) describes the
profile, full and incremental roster updates, and the recalculation of the
even XP split flag. The [social action layout](social-actions.md) describes
the requests. Stage 2 projects that profile into the same UE Fellowship
snapshot consumed by the retail social model.

| Snapshot fields | Source when core is selected |
|---|---|
| Present, name, leader, share XP, even split, open, locked | Core Fellowship profile |
| Member IDs, names, levels, cached XP and luminance, share loot, maximum and current vitals | Core profile and member updates |
| Member display order and rounded XP-share percentages | Retail snapshot, matched by member ID |
| Pending invitation text and context | Retail snapshot |
| Player identity, epochs, generation, observed frame and validity | Retail snapshot |

Retail iterates its local hash table to present the roster. The order can
differ from the order of the decoded events. Retail also derives the displayed
percentage from its even-split table or level-weighted calculation, then
rounds it for each member. The percentage is separate from the even-split
flag on the wire. Preserving these values keeps the selected source compatible
with existing Fellowship panels and with the retail action mailbox.

The reader samples the retail envelope before draining the inbound ring:
messages are recorded before the retail handlers publish their snapshot.
A projection requires an intact ring for the current player and a valid,
complete retail envelope. If the presence or member IDs disagree, or the
retail sequence moves before the consumer reads the projection, the reader
uses the bridge snapshot until the two sources can be paired again.

## Chat lines

The server sends no chat when a fellowship changes. Retail's client writes these lines to the chat scroll itself, in
chat type 0, when its fellowship system applies an event. Every sentence is in the client's own string pool (beside
`gmFellowshipUI`'s); names are the fellow records' names (`+Kadaruna` for an admin), and the fellowship's name is its
profile name.

| Event | The local player is | Line |
|---|---|---|
| Full update (`0x02BE`) creating the local fellowship | its leader | `You have created the Fellowship of %s.` |
| the same | a member | `You have been recruited into the %s fellowship, a fellowship led by %s.` (name, leader) |
| Update fellow (`0x02C0`) for a fellow not yet in it | in it | `%s is now a member of your Fellowship.` |
| Quit (`0x00A3`) | the one who quit | `You are no longer a member of the %s Fellowship.` |
| the same | another member | `%s has left your Fellowship.` |
| Dismiss (`0x00A4`) | the one dismissed | `%s has dismissed you from the Fellowship.` (the leader) |
| the same | the leader | `You dismiss %s from your Fellowship.` |
| the same | another member | `%s has been dismissed from the Fellowship.` |
| Disband (`0x02BF`) | the leader | `You have disbanded your Fellowship.` |
| the same | a member | `%s has disbanded your Fellowship.` (the leader) |

"Creating" means the client held no fellowship before the update: `ClientFellowshipSystem::Handle_Fellowship_FullUpdate`
(`0x56A160`) builds its fellowship only when `m_pFellowship` is null. That state starts empty each session, so a full
update at login counts as creating it too; ACE never sends one there, as it takes a player out of their fellowship at
logout. A full update for a fellowship the player is already in writes nothing; a new fellow is announced by its update
(`Handle_Fellowship_UpdateFellow` raises FellowAdded only for an id that was not a fellow). The recruit line's article
is the client format's second slot; it reads "a" in every capture.

Retail writes nothing for the player who recruits until the other one answers. Native adds a line of its own there,
`You ask %s to join your fellowship.`, once the request is sent (#10119).

Native (#6730): the session keeps the fellowship as the last event left it and writes the same lines from it, since the
world state it reads has already applied the event. Applying it moves the event's names and member list into the world
state, so names come from the applied fellowship (the kept one for a departure or disband) and the event gives only its
ids.
