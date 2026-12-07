# Native held-object attachment publication

The parent relation is physics state, separate from inventory ownership.
PhysicsDesc carries a parent object ID and holding-location ID. ParentEvent
also selects the child's placement. A packed inventory item is not a held
object merely because its container is the player.

Retail CPhysicsObj::set_parent (0x516590) resolves the holding location through
the parent's Setup, leaves the child's independent world placement, and adopts
the parent's cell. CPhysicsObj::add_child (0x510340) uses the holding record's
part ID and rigid relative frame. Each Setup holding record contains a u32
location key, u32 part ID, and seven f32 frame components, in the existing
DAT frame order. Connection points use the same record layout but are a
separate table.

CPhysicsObj::UpdateChild (0x513850) selects the parent part's current world
frame when its part index is in range, otherwise the parent object frame.
It composes that frame with the holding frame. The parent part origin already
includes parent scale. The holding offset and child's own scale do not inherit
that scale a second time. The child's placement controls its own part pose,
not its holding location.

The child's published placement must be the resolved placement, not the wire
request. CPartArray::SetPlacementFrame (0x519F00) looks up the requested ID in
the child's Setup, then falls back to Default (0) when it is absent. If neither
entry exists, the sequence has no placement frame and its ID is still zero.
Preserve a requested placement that exists, including Resting (101). Resolve
this on the transport owner using the cached child Setup; leave the original
wire description intact. This applies to local and remote held items alike.
Carry the child's position timestamp with that resolution and reject a stale
snapshot after a newer parent/placement event, even if parent and location
are unchanged.
For example, the Buckler's Setup lacks requested Shield placement 6, so retail
publishes 0. Publishing 6 makes the shared mesh resolver fall back to its
Resting-preferring canonical mesh, rotating the shield by a quarter turn even
though the holder part and attachment frame agree.

The native publisher must include each resolved held object exactly once in
the main object table, with its resolved world pose, cell, own Setup and own
scale. It must pair that row with AcAttachmentFrame's parent, part, location
and rigid part-relative frame. Local and remote holders use the same rule.
Resolve nested relations through a placed root, and omit unresolved parents,
unknown holding locations and cycles. Removing a parent relation removes its
companion record immediately. Inventory-only children remain absent from the
world table; a dropped item returns through ordinary world placement.

Collect attachment poses on the native transport owner using the existing
movement DAT caches and current local/remote playback. Publish them under the
same lock as the world pose snapshots. The game-thread reader gives the object
and attachment snapshots one frame index, and sends the paired companion to
the presentation domain. A complete empty companion clears old attachments;
bounded publication marks truncation if records do not fit. No shared-memory
layout or version changes are required.
