#include "AcCoreInventoryProjection.h"

#include "AcBridgeReader.h"
#include "AcBridgeReaderScratch.h"
#include "AcInventoryOrderChange.h"
#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcShadowState.h"

bool FAcBridgeReader::RefreshRetailInventoryEnvelope(uint32 BridgeEpoch)
{
	if (RetailInventoryBridgeEpoch != BridgeEpoch)
	{
		RetailInventorySequence = 0;
		RetailInventoryBridgeEpoch = 0;
	}
	if (!RetailInventoryEnvelope)
	{
		RetailInventoryEnvelope = MakeUnique<AcInventorySnapshot>();
	}
	FAcInventorySnapshotState Checked;
	bool bRejected = false;
	if (!ReadBridgeInventory(RetailInventorySequence, Checked, RetailInventoryEnvelope.Get(), &bRejected))
	{
		if (bRejected)
		{
			RetailInventorySequence = 0;
			RetailInventoryBridgeEpoch = 0;
			ClearCoreInventory();
		}
		return bRejected;
	}
	RetailInventoryBridgeEpoch = Checked.BridgeEpoch;
	return true;
}

static TMap<uint32, FAcInventoryPosition> ReplayInventoryOrder(const AcInventorySnapshot& Retail,
	TConstArrayView<FAcInventoryOrderChange> PendingChanges)
{
	TMap<uint32, FAcInventoryPosition> Positions;
	if (PendingChanges.IsEmpty())
	{
		return Positions;
	}

	Positions.Reserve(static_cast<int32>(Retail.header.node_count));
	for (uint32 Index = 0; Index < Retail.header.node_count; ++Index)
	{
		const AcInventoryNode& Node = Retail.nodes[Index];
		Positions.Add(Node.iid, {Node.parent_iid, Node.slot_kind, Node.ordinal});
	}

	// Replay against the sampled positions. The final graph already has the
	// new parents, so it cannot identify each change's old slot.
	for (const FAcInventoryOrderChange& Change : PendingChanges)
	{
		if (Change.ContainerToClear)
		{
			for (auto Position = Positions.CreateIterator(); Position; ++Position)
			{
				if (Position.Value().ParentId == Change.ContainerToClear &&
					Position.Value().SlotKind != AC_INVENTORY_SLOT_WIELDED)
				{
					Position.RemoveCurrent();
				}
			}
			continue;
		}
		const FAcInventoryPosition* Previous = Positions.Find(Change.ItemId);
		const TOptional<FAcInventoryPosition>& Destination = Change.Destination;
		if ((!Previous && !Destination) ||
			(Previous && Destination && Previous->IsSameList(*Destination) && Previous->Ordinal == Destination->Ordinal))
		{
			continue;
		}
		for (TPair<uint32, FAcInventoryPosition>& Entry : Positions)
		{
			if (Entry.Key == Change.ItemId)
			{
				continue;
			}
			FAcInventoryPosition& Sibling = Entry.Value;
			if (Previous && Sibling.IsSameList(*Previous) && Sibling.Ordinal > Previous->Ordinal)
			{
				--Sibling.Ordinal;
			}
			if (Destination && Sibling.IsSameList(*Destination) && Sibling.Ordinal >= Destination->Ordinal)
			{
				++Sibling.Ordinal;
			}
		}
		if (Destination)
		{
			Positions.Add(Change.ItemId, *Destination);
		}
		else
		{
			Positions.Remove(Change.ItemId);
		}
	}
	return Positions;
}

static void ApplyRetailInventoryEnvelope(const AcCore::FShadowState& State, const AcInventorySnapshot& Retail,
	AcInventorySnapshot& Projection, TConstArrayView<FAcInventoryOrderChange> PendingChanges)
{
	AcInventorySnapshotHeader& Header = Projection.header;
	const AcInventorySnapshotHeader& RetailHeader = Retail.header;
	// The mailbox validates the retail epoch and generation. These are also the
	// generation floors returned with completed operations and used by the UI.
	Header.player_epoch = RetailHeader.player_epoch;
	Header.generation_lo = RetailHeader.generation_lo;
	Header.generation_hi = RetailHeader.generation_hi;
	Header.item_capacity = RetailHeader.item_capacity;
	Header.container_capacity = RetailHeader.container_capacity;
	Header.flags |= RetailHeader.flags &
		(AC_INVENTORY_SNAPSHOT_HERITAGE_KNOWN | AC_INVENTORY_SNAPSHOT_AETHERIA_KNOWN |
			AC_INVENTORY_SNAPSHOT_GENDER_KNOWN | AC_INVENTORY_SNAPSHOT_PLAYER_KILLER_STATUS_KNOWN);
	Header.heritage_group = RetailHeader.heritage_group;
	Header.aetheria_bitfield = RetailHeader.aetheria_bitfield;
	Header.gender = RetailHeader.gender;
	Header.player_killer_status = RetailHeader.player_killer_status;

	TMap<uint32, const AcInventoryNode*> RetailItems;
	RetailItems.Reserve(static_cast<int32>(RetailHeader.node_count));
	for (uint32 Index = 0; Index < RetailHeader.node_count; ++Index)
	{
		RetailItems.Add(Retail.nodes[Index].iid, &Retail.nodes[Index]);
	}
	const TMap<uint32, FAcInventoryPosition> Positions = ReplayInventoryOrder(Retail, PendingChanges);
	uint32 MainPackOccupancy = 0;
	uint32 SidePackOccupancy = 0;
	for (uint32 Index = 0; Index < Header.node_count; ++Index)
	{
		AcInventoryNode& Node = Projection.nodes[Index];
		if (const AcInventoryNode* const* Found = RetailItems.Find(Node.iid))
		{
			const AcInventoryNode& RetailNode = **Found;
			const AcInventoryNode WireNode = Node;
			Node = RetailNode;
			Node.parent_iid = WireNode.parent_iid;
			Node.parent_kind = WireNode.parent_kind;
			Node.slot_kind = WireNode.slot_kind;
			Node.depth = WireNode.depth;
			Node.wielded = WireNode.wielded;
			Node.current_wield_location = WireNode.current_wield_location;
			if (RetailNode.parent_iid != Node.parent_iid || RetailNode.slot_kind != Node.slot_kind ||
				RetailNode.current_wield_location != Node.current_wield_location)
			{
				Node.ordinal = WireNode.ordinal;
			}
			const AcCore::FShadowItem& WireItem = State.GetItems().at(Node.iid);
			if (WireItem.StackSize || State.GetObjects().count(Node.iid) != 0)
			{
				Node.stack_size = WireNode.stack_size;
				Node.metadata_flags |= AC_INVENTORY_META_STACK;
			}
		}
		if (const FAcInventoryPosition* Position = Positions.Find(Node.iid);
			Position && !Node.wielded && Position->ParentId == Node.parent_iid && Position->SlotKind == Node.slot_kind)
		{
			Node.ordinal = Position->Ordinal;
		}
		if (Node.parent_kind == AC_INVENTORY_PARENT_PLAYER)
		{
			MainPackOccupancy += Node.slot_kind == AC_INVENTORY_SLOT_ITEM ? 1u : 0u;
			SidePackOccupancy += Node.slot_kind == AC_INVENTORY_SLOT_CONTAINER ? 1u : 0u;
		}
	}
	Header.main_pack_free_slots = Header.item_capacity - FMath::Min(Header.item_capacity, MainPackOccupancy);
	Header.container_free_slots = Header.container_capacity - FMath::Min(Header.container_capacity, SidePackOccupancy);
}

void FAcBridgeReader::PublishCoreInventory(const AcCore::FShadowState& State, uint32 BridgeEpoch,
	TConstArrayView<FAcInventoryOrderChange> PendingChanges)
{
	AcInventorySnapshot& Projection = *GetScratch().GetInventory();
	constexpr uint32 RequiredFlags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
	if (!BridgeEpoch || RetailInventoryBridgeEpoch != BridgeEpoch ||
		RetailInventoryEnvelope->header.player_iid != State.GetPlayerId() ||
		!RetailInventoryEnvelope->header.player_epoch ||
		(RetailInventoryEnvelope->header.flags & RequiredFlags) != RequiredFlags ||
		!AcProjectCoreInventory(State, Projection))
	{
		ClearCoreInventory();
		return;
	}
	ApplyRetailInventoryEnvelope(State, *RetailInventoryEnvelope, Projection, PendingChanges);

	// Burden can change while the ownership graph and transaction generation are idle.
	static const AcCore::FQualityTables Tables{}; // Burden uses no DAT formulas.
	const AcCore::FDerivedQualities Qualities(*State.GetQualities(), State.GetEnchantmentRegistry(), Tables);
	const AcCore::FBurden Burden = Qualities.GetBurden();
	const int32 Weight = FMath::Max(0, Burden.Weight);
	const int32 Capacity = FMath::Max(0, Burden.Capacity);
	const int32 Encumbrance = !Capacity || Weight < Capacity ? 0 : Weight < 2ll * Capacity ? 1 : 2;
	CoreInventoryBurden = {Weight, Capacity, Encumbrance};
	// This path publishes burden beside the snapshot (ResolveInventoryBurden), so a burden-only change must not
	// differ in the header and re-apply the graph; the native reader is the one that reads it there (#5743).
	Projection.header.current_burden = 0;
	Projection.header.maximum_burden = 0;
	Projection.header.encumbrance_state = 0;

	PublishCoreInventorySnapshot(Projection, BridgeEpoch);
}

void FAcBridgeReader::PublishCoreInventorySnapshot(AcInventorySnapshot& Projection, uint32 BridgeEpoch)
{
	const SIZE_T NodeBytes = Projection.header.node_count * sizeof(AcInventoryNode);
	if (HasCoreInventory() && CoreInventoryBridgeEpoch == BridgeEpoch)
	{
		Projection.header.seq = CoreInventory->header.seq;
		if (NativeLobby)
		{
			Projection.header.generation_lo = CoreInventory->header.generation_lo;
		}
		if (FMemory::Memcmp(&CoreInventory->header, &Projection.header, sizeof(Projection.header)) == 0 &&
			FMemory::Memcmp(CoreInventory->nodes, Projection.nodes, NodeBytes) == 0)
		{
			return;
		}
	}

	if (!CoreInventory)
	{
		CoreInventory = MakeUnique<AcInventorySnapshot>();
	}
	CoreInventorySequence += 2u;
	if (CoreInventorySequence == 0)
	{
		CoreInventorySequence = 2u;
	}
	Projection.header.seq = CoreInventorySequence;
	if (NativeLobby)
	{
		Projection.header.generation_lo = CoreInventorySequence;
	}
	CoreInventory->header = Projection.header;
	FMemory::Memcpy(CoreInventory->nodes, Projection.nodes, NodeBytes);
	CoreInventoryBridgeEpoch = BridgeEpoch;
}
