# Stage 1 stored-state comparisons

The shadow compares wire-derived state with the retail bridge in the same
player session. The counters report sampled frames, compared fields, and
sustained divergence episodes. A mismatch must persist across sampled frames
for at least one second because the raw ring and bridge publish independently.

| Domain | Wire state | Retail bridge comparison |
|---|---|---|
| Housing | [HouseData, HouseStatus, marker profile and access updates](housing-events.md) | Explicit ownership, property and owner identity, dates and payment rows, and access flags and guests. The bridge's house snapshot captures the full HouseData notice. After a standalone rent update, the affected rent field waits for a fresh HouseData notice. Access rows require the HAR version the bridge publishes. |
| Books | [Contents and page data](book-events.md) | Open book identity and limits, page count, inscription when supplied, and the selected published page's author and text. The bridge supplies the selection. The shadow skips truncated strings. |
| Contracts | [Tracker table and row updates](contract-tracker-events.md) | Tracked IDs, stages, and both server times. A full table establishes the total count. Individual updates establish only the affected IDs. On bridge overflow, omitted rows are unavailable. |
| Fellowship | [Full profile, member changes, departures, and disband](social-events.md#fellowship-profile) | Presence, roster and settings, and each member's name, level, loot flags, cached XP and luminance, and vitals. Completion events carry no replacement roster. |
| Allegiance | [AllegianceUpdate profile](social-events.md#allegiance-profile) | Presence, counts, name when present in the profile version, monarch, patron, rank, and direct vassals. A profile query response is independent of the character's own hierarchy. |

Log totals describe only fields with state on both sides. In particular,
retail's book visibility and selection, pending social invites, calculated
XP shares, and contract catalog text are outside these wire projections.
