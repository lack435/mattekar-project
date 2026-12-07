# Title presentation on the retail backend

The [login table](first-light-messages.md#charactertitletable-0x0029)
establishes the earned roster and displayed title. Later
[title updates](title-updates.md) insert new IDs at the front and
optionally change the displayed ID. UE resolves these IDs with its
title catalog and sorts the visible list by name.

When Titles selects the core, the earned list and displayed ID come
from the wire model. The retail snapshot still supplies player identity,
epochs, and the generation checked by the [title action](title-actions.md).
The reader samples the retail snapshot before draining the inbound ring.
It checks the displayed ID and earned count before pairing a candidate
with that snapshot, since an event is tapped before its retail handler
publishes the corresponding generation.

The reader falls back to the bridge when the core baseline is missing,
the ring is incomplete, or the snapshots cannot be paired. A core table
outside the UE reader's bounds, with zero or duplicate IDs, or with a
displayed ID missing from the earned list is ineligible for presentation.
