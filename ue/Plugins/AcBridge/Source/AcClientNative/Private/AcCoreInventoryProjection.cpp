#include "AcCoreInventoryProjection.h"

#include "AcCore/AcDerivedQualities.h"
#include "AcCore/AcItemNames.h"
#include "AcCore/AcShadowState.h"
#include "Containers/Map.h"
#include "Math/UnrealMathUtility.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

void AcCopyCoreItemMetadata(const AcCore::FPublicWeenieDesc& Description, AcInventoryNode& Out)
{
	Out.wcid = Description.WeenieClassId;
	Out.item_type = Description.ItemType;
	Out.client_flags = Description.DescriptionFlags;
	Out.valid_wield_locations = Description.ValidLocations;
	Out.item_capacity = FMath::Max<int32>(0, Description.ItemCapacity);
	Out.container_capacity = FMath::Max<int32>(0, Description.ContainerCapacity);
	Out.stack_size = Description.StackSize;
	Out.max_stack_size = Description.MaxStackSize;
	Out.base_burden = Description.Burden;
	Out.base_value = Description.Value;
	Out.material = Description.MaterialType;
	Out.workmanship = Description.Workmanship;
	Out.base_icon_did = Description.IconId;
	Out.underlay_icon_did = Description.IconUnderlayId;
	Out.overlay_icon_did = Description.IconOverlayId;
	Out.useability = Description.Useability;
	Out.ui_effects = Description.Effects;
	Out.structure = Description.Structure;
	Out.max_structure = Description.MaxStructure;
	Out.cooldown_id = Description.CooldownId < 0x8000u ? Description.CooldownId : 0u;
	Out.clothing_priority = Description.Priority;
	Out.metadata_flags = AC_INVENTORY_META_WIELD | AC_INVENTORY_META_CAPACITY | AC_INVENTORY_META_STACK |
		AC_INVENTORY_META_BURDEN_VALUE | AC_INVENTORY_META_ICONS | AC_INVENTORY_META_STRUCTURE |
		AC_INVENTORY_META_COOLDOWN | AC_INVENTORY_META_CLOTHING_PRIORITY;
	if (FMath::IsFinite(Out.workmanship) && Out.workmanship >= 0.0f)
	{
		Out.metadata_flags |= AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
	}
	else
	{
		Out.workmanship = 0.0f;
	}
	const std::string Name = AcCore::FormatItemDisplayName(Description);
	if (!Name.empty())
	{
		FMemory::Memcpy(Out.name, Name.data(), FMath::Min(Name.size(), sizeof(Out.name) - 1));
		Out.metadata_flags |= AC_INVENTORY_META_NAME;
	}
}

AcCore::FBurden AcProjectCoreBurden(const AcCore::FShadowState& State)
{
	static const AcCore::FQualityTables BurdenTables{}; // Burden uses no DAT formulas.
	return State.GetQualities()
		? AcCore::FDerivedQualities(*State.GetQualities(), State.GetEnchantmentRegistry(), BurdenTables).GetBurden()
		: AcCore::FBurden{};
}

bool AcProjectCoreInventory(const AcCore::FShadowState& State, AcInventorySnapshot& Out)
{
	constexpr uint32 ItemTypeContainer = 0x200u;
	const uint32 Player = State.GetPlayerId();
	if (Player == 0 || !State.GetQualities())
	{
		return false;
	}

	AcInventorySnapshotHeader& Header = Out.header;
	Header = {};
	Header.schema = AC_INVENTORY_SNAPSHOT_SCHEMA;
	Header.byte_size = sizeof(AcInventorySnapshot);
	Header.flags = AC_INVENTORY_SNAPSHOT_VALID | AC_INVENTORY_SNAPSHOT_COMPLETE;
	Header.player_iid = Player;
	Header.root_iid = Player;
	// A retail inventory transaction requires the bridge's nonzero player epoch.
	// This projection owns presentation and carries no retail transaction identity.
	Header.player_epoch = 0;
	// The player's burden and the band it falls in, under one, under two and at two or more capacities
	// (re/wire/ui-indicators.md).
	const AcCore::FBurden Burden = AcProjectCoreBurden(State);
	const uint32 Weight = static_cast<uint32>(FMath::Max(0, Burden.Weight));
	const uint32 Capacity = static_cast<uint32>(FMath::Max(0, Burden.Capacity));
	Header.current_burden = Weight;
	Header.maximum_burden = Capacity;
	Header.encumbrance_state = !Capacity || Weight < Capacity ? 0u : Weight < 2ull * Capacity ? 1u : 2u;

	const std::map<uint32, AcCore::FShadowItem>& Items = State.GetItems();
	const std::map<uint32, AcCore::FShadowObject>& Objects = State.GetObjects();
	TMap<TPair<uint32, uint32>, uint32> NextOrdinal;
	for (const auto& [Id, Item] : Items)
	{
		uint32 Ancestor = Item.ParentId;
		uint32 Depth = 0;
		while (Ancestor != 0 && Ancestor != Player && Depth <= AC_INVENTORY_MAX_DEPTH)
		{
			const auto Found = Items.find(Ancestor);
			Ancestor = Found == Items.end() ? 0u : Found->second.ParentId;
			++Depth;
		}
		if (Ancestor != Player)
		{
			continue; // Objects on the ground or in somebody else's inventory.
		}
		if (Id == 0 || Id == Player || Depth > AC_INVENTORY_MAX_DEPTH ||
			Header.node_count == AC_INVENTORY_MAX_NODES || (Depth != 0 && Item.bWielded))
		{
			return false;
		}

		AcInventoryNode& Node = Out.nodes[Header.node_count++];
		Node = {};
		Node.iid = Id;
		Node.parent_iid = Item.ParentId;
		Node.depth = Depth;
		Node.wielded = Item.bWielded;
		Node.current_wield_location = Item.WieldLocation;
		if (const auto Found = Objects.find(Id); Found != Objects.end())
		{
			AcCopyCoreItemMetadata(Found->second.Description.Weenie, Node);
		}
		if (Item.StackSize)
		{
			Node.stack_size = *Item.StackSize;
			Node.metadata_flags |= AC_INVENTORY_META_STACK;
		}
		if (Item.bWielded)
		{
			Node.parent_kind = AC_INVENTORY_PARENT_WIELDER;
			Node.slot_kind = AC_INVENTORY_SLOT_WIELDED;
			++Header.equipped_count;
		}
		else
		{
			Node.parent_kind = Depth == 0 ? AC_INVENTORY_PARENT_PLAYER : AC_INVENTORY_PARENT_CONTAINER;
			const bool bPack = Item.IsPackSlot.value_or((Node.item_type & ItemTypeContainer) != 0u);
			Node.slot_kind = bPack ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM;
			Header.direct_count += Depth == 0;
			++Header.recursive_count;
		}
		uint32& Next = NextOrdinal.FindOrAdd({Node.parent_iid, Node.slot_kind});
		Node.ordinal = Item.InventoryOrdinal.value_or(Next);
		Next = FMath::Max(Next, Node.ordinal + 1);
	}
	Header.declared_node_count = Header.node_count;
	return true;
}
