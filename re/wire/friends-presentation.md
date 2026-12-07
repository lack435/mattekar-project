# Friends presentation on the retail backend

The core retains the FriendsUpdate list from the [login table and
incremental updates](login-messages.md#world-info-motd-and-friendsupdate).
Types 0 and 1 populate the stored roster. Removal requires the ID and
byte-exact name, as recorded in the [shadow behavior](shadow-state.md#friends-projection).

The core supplies the displayed names and membership from the ID-keyed
roster. The retail snapshot supplies the online indicator, which can
refresh without replacing a stored entry on [type 4](social-actions.md#friends).
UE sorts online entries first and then sorts by name. Player identity
and the transaction generation for friend actions also come from retail.

The reader pairs the core list with a complete retail snapshot of the
same IDs. It falls back to the bridge when that pairing fails, a full
list has yet to arrive, or the inbound ring is incomplete.
