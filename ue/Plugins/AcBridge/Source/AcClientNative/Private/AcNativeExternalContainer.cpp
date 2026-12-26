#include "AcNativeExternalContainer.h"

#include "AcCore/AcDatContainer.h"
#include "AcCore/AcShadowState.h"
#include "AcCore/AcUiStrings.h"
#include "AcCoreInventoryProjection.h"
#include "AcCore/AcInboundMessages.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/UnrealMemory.h"
#include <vector>

static constexpr uint32 ContainerItemType = 0x200u;
static constexpr uint32 OpenableDescriptionFlag = 0x1u;
static constexpr uint32 CorpseDescriptionFlag = 0x2000u;

static const AcCore::FPublicWeenieDesc* FindExternalDescription(const AcCore::FShadowState& World, uint32 Id)
{
	const auto Found = World.GetObjects().find(Id);
	return Found == World.GetObjects().end() ? nullptr : &Found->second.Description.Weenie;
}

void FAcNativeExternalContainer::SetHouseStorageClassId(uint32 ClassId)
{
	if (HouseStorageClassId != ClassId)
	{
		HouseStorageClassId = ClassId;
		++SessionRevision;
	}
}

uint32 FAcNativeExternalContainer::ReadHouseStorageClassId(AcCore::FDatContainer& Portal)
{
	// The installed enum map supplies the class used by the stock storage predicate.
	constexpr uint32 MasterMapId = 0x25000000u;
	constexpr uint32 WeenieClassCategory = 0x0Cu;
	constexpr uint32 HouseStorageEnum = 0x10000001u;
	std::vector<uint8_t> Bytes;
	AcCore::FUiEnumIdMap Master;
	AcCore::FUiEnumIdMap Classes;
	if (!Portal.ReadBytes(MasterMapId, Bytes) || !AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Master) ||
		!Portal.ReadBytes(Master.FindId(WeenieClassCategory), Bytes) ||
		!AcCore::FUiEnumIdMap::Decode(Bytes.data(), Bytes.size(), Classes))
	{
		return 0;
	}
	return Classes.FindId(HouseStorageEnum);
}

bool FAcNativeExternalContainer::BeginUse(const AcCore::FShadowState& World, uint32 ItemId,
	bool bExplicitClose, double Deadline, uint32& OutLeftId)
{
	OutLeftId = 0;
	if (ItemId == OpenId)
	{
		if (bExplicitClose)
		{
			ExplicitCloseId = ItemId;
		}
		return false;
	}
	const AcCore::FPublicWeenieDesc* Description = FindExternalDescription(World, ItemId);
	const auto Item = World.GetItems().find(ItemId);
	if (bExplicitClose || !Description || !(Description->ItemType & ContainerItemType) ||
		!(Description->DescriptionFlags & OpenableDescriptionFlag) ||
		(Item != World.GetItems().end() ? Item->second.ParentId != 0 : Description->ContainerId != 0 || Description->WielderId != 0))
	{
		return false;
	}
	const bool bRepeat = IsOpening(ItemId);
	if (Description->DescriptionFlags & CorpseDescriptionFlag)
	{
		bool bWasOpened = false;
		OpenedCorpses.Add(ItemId, &bWasOpened);
		bOpeningFirstTry = !bWasOpened || (bRepeat && bOpeningFirstTry);
	}
	if (OpeningId != ItemId)
	{
		OutLeftId = EndViewing();
		++SessionGeneration;
	}
	OpeningId = ItemId;
	OpeningDeadline = Deadline;
	ClosedId = 0;
	CloseReason = AC_EXTERNAL_CLOSE_NONE;
	++SessionRevision;
	return true;
}

void FAcNativeExternalContainer::FailUse(uint32 ItemId, bool bExplicitClose)
{
	if (bExplicitClose && ExplicitCloseId == ItemId)
	{
		ExplicitCloseId = 0;
	}
	else if (!bExplicitClose && OpeningId && OpeningId == ItemId)
	{
		OpeningId = 0;
		++SessionRevision;
	}
}

void FAcNativeExternalContainer::ExpireOpen(double Now)
{
	if (IsOpenOverdue(Now))
	{
		FailUse(OpeningId, false);
	}
}

void FAcNativeExternalContainer::Close(uint32 Reason)
{
	ClosedId = OpenId;
	CloseReason = Reason;
	LeftCorpseId = OpenedCorpses.Contains(OpenId) ? OpenId : 0;
	OpenId = 0;
	ExplicitCloseId = 0;
	++SessionRevision;
}

uint32 FAcNativeExternalContainer::FindLeftCorpse(const AcCore::FShadowState& World) const
{
	const uint32 CorpseId = OpenId && ExplicitCloseId == OpenId && OpenedCorpses.Contains(OpenId) ? OpenId : LeftCorpseId;
	if (CorpseId)
	{
		for (const auto& [Id, Placement] : World.GetItems())
		{
			if (Placement.ParentId == CorpseId)
			{
				return CorpseId;
			}
		}
	}
	return 0;
}

uint32 FAcNativeExternalContainer::EndViewing()
{
	const uint32 LeftId = OpenId ? OpenId : OpeningId;
	const bool bCloseSent = OpenId && ExplicitCloseId == OpenId;
	FailUse(OpeningId, false);
	if (OpenId)
	{
		Close(AC_EXTERNAL_CLOSE_USER);
	}
	return bCloseSent ? 0 : LeftId;
}

bool FAcNativeExternalContainer::IsEndedBy(const AcCore::FShadowState& World,
	const AcCore::FInboundMessage& Message) const
{
	using AcCore::EInventoryEventType;
	const uint32 ViewedId = OpenId ? OpenId : OpeningId;
	const uint32 PlayerId = World.GetPlayerId();
	if (!ViewedId || !PlayerId)
	{
		return false;
	}
	// "Unable to move to object!"
	const auto IsApproachFailure = [](uint32 Error) { return Error == 0x23u || (Error >= 0x37u && Error <= 0x39u); };
	if (const auto* Communication = std::get_if<AcCore::FCommunicationEvent>(&Message.Payload))
	{
		const auto* Error = std::get_if<AcCore::FCommunicationError>(&Communication->Payload);
		return Error && (!Communication->Envelope || Communication->Envelope->ObjectId == PlayerId) &&
			IsApproachFailure(Error->ErrorCode);
	}
	const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
	if (!Event || Event->Envelope.ObjectId != PlayerId)
	{
		return false;
	}
	switch (Event->Type)
	{
	case EInventoryEventType::PutInContainer:
		return std::get<AcCore::FPutInContainerEvent>(Event->Payload).Placement.ItemId == ViewedId;
	case EInventoryEventType::Wield:
		return std::get<AcCore::FWieldItem>(Event->Payload).ItemId == ViewedId;
	case EInventoryEventType::Drop:
		return std::get<uint32>(Event->Payload) == ViewedId;
	case EInventoryEventType::UseDone:
		return IsApproachFailure(std::get<uint32>(Event->Payload));
	default:
		return false;
	}
}

void FAcNativeExternalContainer::Observe(const AcCore::FShadowState& World, const AcCore::FInboundMessage& Message)
{
	using AcCore::EInventoryEventType;
	if (const auto* Event = std::get_if<AcCore::FInventoryEvent>(&Message.Payload);
		Event && World.GetPlayerId() && Event->Envelope.ObjectId == World.GetPlayerId())
	{
		if (Event->Type == EInventoryEventType::ViewContents && OpeningId &&
			std::get<AcCore::FContainerContents>(Event->Payload).ContainerId == OpeningId)
		{
			OpenId = OpeningId;
			if (const AcCore::FPublicWeenieDesc* Description = FindExternalDescription(World, OpenId);
				Description && (Description->DescriptionFlags & CorpseDescriptionFlag))
			{
				OpenedCorpses.Add(OpenId);
			}
			OpeningId = 0;
			LeftCorpseId = 0;
			ExplicitCloseId = 0;
			++SessionRevision;
		}
		else if (Event->Type == EInventoryEventType::CloseContainer && OpenId &&
			std::get<uint32>(Event->Payload) == OpenId)
		{
			Close(ExplicitCloseId == OpenId ? AC_EXTERNAL_CLOSE_USER : AC_EXTERNAL_CLOSE_SERVER);
		}
	}
	if (const auto* Deleted = std::get_if<AcCore::FDeleteObject>(&Message.Payload);
		Deleted && World.GetObjects().count(Deleted->ObjectId) == 0)
	{
		if (OpenId && Deleted->ObjectId == OpenId)
		{
			Close(AC_EXTERNAL_CLOSE_RANGE);
		}
		FailUse(Deleted->ObjectId, false);
		OpenedCorpses.Remove(Deleted->ObjectId);
		if (Deleted->ObjectId == LeftCorpseId)
		{
			LeftCorpseId = 0;
		}
	}
}

namespace
{
	struct FExternalChild
	{
		uint32 Id = 0;
		const AcCore::FShadowItem* Placement = nullptr;
		const AcCore::FPublicWeenieDesc* Description = nullptr;
		AcInventorySlotKind SlotKind = AC_INVENTORY_SLOT_NONE;
	};
}

static void CopyRootDescription(const AcCore::FPublicWeenieDesc& Description, AcExternalContainerSnapshotHeader& Out)
{
	AcInventoryNode Root{};
	AcCopyCoreItemMetadata(Description, Root);
	Out.wcid = Root.wcid;
	Out.item_type = Root.item_type;
	Out.base_icon_did = Root.base_icon_did;
	Out.underlay_icon_did = Root.underlay_icon_did;
	Out.overlay_icon_did = Root.overlay_icon_did;
	Out.client_flags = Root.client_flags;
	Out.useability = Root.useability;
	Out.ui_effects = Root.ui_effects;
	Out.item_capacity = static_cast<uint32>(Description.ItemCapacity);
	Out.container_capacity = static_cast<uint32>(Description.ContainerCapacity);
	FMemory::Memcpy(Out.name, Root.name, sizeof(Out.name));
	if (Description.HookType && Description.HookItemTypes)
	{
		Out.external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
	}
}

static void CopyExternalChildren(const AcCore::FShadowState& World, AcExternalContainerSnapshot& Out)
{
	AcExternalContainerSnapshotHeader& Header = Out.header;
	TMap<uint32, TArray<FExternalChild>> Children;
	for (const auto& [Id, Placement] : World.GetItems())
	{
		if (!Placement.ParentId || Placement.bWielded)
		{
			continue;
		}
		const AcCore::FPublicWeenieDesc* Description = FindExternalDescription(World, Id);
		const bool bPack = Placement.IsPackSlot.value_or(Description && (Description->ItemType & ContainerItemType));
		Children.FindOrAdd(Placement.ParentId).Add({Id, &Placement, Description,
			bPack ? AC_INVENTORY_SLOT_CONTAINER : AC_INVENTORY_SLOT_ITEM});
	}

	// Walk the root's items then packs, followed by each pack's own lists.
	uint32 ParentId = Header.root_iid;
	uint32 Depth = 0;
	uint32 NextPack = 0;
	for (;;)
	{
		if (TArray<FExternalChild>* List = Children.Find(ParentId))
		{
			Header.declared_node_count += List->Num();
			List->StableSort([](const FExternalChild& Left, const FExternalChild& Right)
			{
				return Left.SlotKind == Right.SlotKind ?
					Left.Placement->InventoryOrdinal.value_or(MAX_uint32) < Right.Placement->InventoryOrdinal.value_or(MAX_uint32) :
					Left.SlotKind < Right.SlotKind;
			});
			uint32 ItemOrdinal = 0;
			uint32 PackOrdinal = 0;
			for (const FExternalChild& Child : *List)
			{
				if (!Child.Id || Child.Id == Header.root_iid || Depth > AC_INVENTORY_MAX_DEPTH)
				{
					Header.flags |= AC_INVENTORY_SNAPSHOT_MALFORMED_GRAPH;
					continue;
				}
				if (Header.node_count == AC_EXTERNAL_MAX_NODES || (!Depth && Header.direct_count == AC_EXTERNAL_MAX_DIRECT))
				{
					Header.flags |= AC_INVENTORY_SNAPSHOT_OVERFLOW;
					break;
				}
				AcInventoryNode& Node = Out.nodes[Header.node_count++];
				Node = {};
				Node.iid = Child.Id;
				Node.parent_iid = ParentId;
				Node.parent_kind = Depth ? AC_INVENTORY_PARENT_CONTAINER : AC_INVENTORY_PARENT_EXTERNAL;
				Node.slot_kind = Child.SlotKind;
				Node.ordinal = Node.slot_kind == AC_INVENTORY_SLOT_CONTAINER ? PackOrdinal++ : ItemOrdinal++;
				Node.depth = Depth;
				if (Child.Description)
				{
					AcCopyCoreItemMetadata(*Child.Description, Node);
					Node.item_capacity = static_cast<uint32>(Child.Description->ItemCapacity);
					Node.container_capacity = static_cast<uint32>(Child.Description->ContainerCapacity);
				}
				else
				{
					Header.flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
				}
				if (Child.Placement->StackSize)
				{
					Node.stack_size = *Child.Placement->StackSize;
					Node.metadata_flags |= AC_INVENTORY_META_STACK;
				}
				Header.direct_count += Depth == 0;
			}
		}
		while (NextPack < Header.node_count && Out.nodes[NextPack].slot_kind != AC_INVENTORY_SLOT_CONTAINER)
		{
			++NextPack;
		}
		if (NextPack == Header.node_count)
		{
			break;
		}
		const AcInventoryNode& Pack = Out.nodes[NextPack++];
		ParentId = Pack.iid;
		Depth = Pack.depth + 1;
	}
	Header.recursive_count = Header.node_count - Header.direct_count;
}

void FAcNativeExternalContainer::Project(const AcCore::FShadowState& World, AcExternalContainerSnapshot& Out) const
{
	AcExternalContainerSnapshotHeader& Header = Out.header;
	FMemory::Memzero(Header);
	Header.schema = AC_EXTERNAL_SNAPSHOT_SCHEMA;
	Header.byte_size = sizeof(Out);
	Header.player_iid = World.GetPlayerId();
	Header.session_generation = SessionGeneration;
	if (OpenId)
	{
		Header.root_iid = OpenId;
		Header.requested_iid = OpenId;
		Header.external_flags = AC_EXTERNAL_CONTAINER_ACTIVE;
		Header.flags = AC_INVENTORY_SNAPSHOT_VALID;
		if (const AcCore::FPublicWeenieDesc* Description = FindExternalDescription(World, OpenId))
		{
			CopyRootDescription(*Description, Header);
			if (HouseStorageClassId && Description->WeenieClassId == HouseStorageClassId)
			{
				Header.external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_STORAGE;
			}
			if (Description->HookType && Description->HookItemTypes)
			{
				Header.external_flags |= AC_EXTERNAL_CONTAINER_HOUSE_HOOK;
			}
		}
		else
		{
			Header.flags |= AC_INVENTORY_SNAPSHOT_UNSUPPORTED_STATE;
		}
		CopyExternalChildren(World, Out);
		if (Header.flags == AC_INVENTORY_SNAPSHOT_VALID)
		{
			Header.flags |= AC_INVENTORY_SNAPSHOT_COMPLETE;
		}
	}
	else if (OpeningId)
	{
		Header.root_iid = OpeningId;
		Header.requested_iid = OpeningId;
		Header.external_flags = AC_EXTERNAL_CONTAINER_OPENING;
	}
	else
	{
		Header.root_iid = ClosedId;
		Header.close_reason = CloseReason;
	}
}

bool FAcNativeExternalContainer::Copy(const AcCore::FShadowState& World, uint32 InventoryRevision,
	uint32& InOutRevision, AcExternalContainerSnapshot& Out) const
{
	if (ProjectedSessionRevision != SessionRevision || (OpenId && ProjectedInventoryRevision != InventoryRevision))
	{
		Project(World, Out);
		const SIZE_T NodeBytes = Out.header.node_count * sizeof(AcInventoryNode);
		if (!Published)
		{
			Published = MakeUnique<AcExternalContainerSnapshot>();
		}
		Out.header.seq = Published->header.seq;
		Out.header.generation_lo = Published->header.generation_lo;
		Out.header.generation_hi = Published->header.generation_hi;
		if (FMemory::Memcmp(&Out.header, &Published->header, sizeof(Out.header)) != 0 ||
			FMemory::Memcmp(Out.nodes, Published->nodes, NodeBytes) != 0)
		{
			if (++Out.header.seq == 0)
			{
				++Out.header.seq;
			}
			if (++Out.header.generation_lo == 0)
			{
				++Out.header.generation_hi;
			}
			Published->header = Out.header;
			FMemory::Memcpy(Published->nodes, Out.nodes, NodeBytes);
		}
		ProjectedSessionRevision = SessionRevision;
		ProjectedInventoryRevision = InventoryRevision;
	}
	if (InOutRevision == Published->header.seq)
	{
		return false;
	}
	Out.header = Published->header;
	FMemory::Memcpy(Out.nodes, Published->nodes, Out.header.node_count * sizeof(AcInventoryNode));
	InOutRevision = Out.header.seq;
	return true;
}
