// #3019 (v144): the secure trade session, read for UE; requests go through FAcBridgeInputWriter::SubmitTradeRequest.

#include "AcBridgeReader.h"
#include "AcBridgeReaderHelpers.h"
#include "AcBridgeReaderTypes.h"
#include "HAL/PlatformMisc.h"
#include "Templates/UniquePtr.h"

static bool CopyTradeList(const AcInventoryNode* Nodes, uint32 Count, TArray<FAcInventoryNodeState>& Out)
{
	Out.Reset(static_cast<int32>(Count));
	TSet<uint32> Seen;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const AcInventoryNode& Node = Nodes[Index];
		bool bDuplicate = false;
		Seen.Add(Node.iid, &bDuplicate);
		if (Node.iid == 0u || bDuplicate ||
			(Node.slot_kind != AC_INVENTORY_SLOT_ITEM && Node.slot_kind != AC_INVENTORY_SLOT_CONTAINER))
		{
			return false;
		}
		FAcInventoryNodeState& Copy = Out.AddDefaulted_GetRef();
		Copy.Iid = Node.iid;
		Copy.Wcid = Node.wcid;
		Copy.SlotKind = Node.slot_kind;
		Copy.Ordinal = Index;
		Copy.ItemType = Node.item_type;
		Copy.ClientFlags = Node.client_flags;
		Copy.CurrentWieldLocation = Node.current_wield_location;
		Copy.ValidWieldLocations = Node.valid_wield_locations;
		Copy.ItemCapacity = Node.item_capacity;
		Copy.ContainerCapacity = Node.container_capacity;
		Copy.StackSize = Node.stack_size;
		Copy.MaxStackSize = Node.max_stack_size;
		Copy.BaseBurden = Node.base_burden;
		Copy.BaseValue = Node.base_value;
		Copy.Material = Node.material;
		Copy.Workmanship = Node.workmanship;
		Copy.BaseIconDid = Node.base_icon_did;
		Copy.UnderlayIconDid = Node.underlay_icon_did;
		Copy.OverlayIconDid = Node.overlay_icon_did;
		Copy.Useability = Node.useability;
		Copy.ActionEligibility = Node.action_eligibility;
		Copy.MetadataFlags = Node.metadata_flags;
		Copy.UiEffects = Node.ui_effects;
		Copy.RareId = Node.rare_id;
		if ((Node.metadata_flags & AC_INVENTORY_META_STRUCTURE) != 0u)
		{
			Copy.Structure = Node.structure;
			Copy.MaxStructure = Node.max_structure;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_COOLDOWN) != 0u)
		{
			Copy.CooldownId = Node.cooldown_id;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_CLOTHING_PRIORITY) != 0u)
		{
			Copy.ClothingPriority = Node.clothing_priority;
		}
		if ((Node.metadata_flags & AC_INVENTORY_META_NAME) != 0u)
		{
			Copy.Name = AcCopyInlineName(Node.name, AC_INVENTORY_NAME_MAX);
		}
	}
	return true;
}

bool FAcBridgeReader::ReadBridgeTradeSession(uint32& InOutSeq, FAcTradeSessionState& Out) const
{
	if (Shared == nullptr || Shared->control.magic != AC_BRIDGE_MAGIC ||
		Shared->control.version != AC_BRIDGE_PROTOCOL_VERSION)
	{
		return false;
	}
	const AcTradeSession& Session = Shared->trade.session;
	// 49 KB: copied to the heap, and only when the session changed.
	TUniquePtr<AcTradeSession> Copy;
	for (int32 Attempt = 0; Attempt < 8; ++Attempt)
	{
		const uint32 Seq = Session.seq;
		if (Seq == 0u || (Seq & 1u) != 0u)
		{
			continue;
		}
		if (Seq == InOutSeq)
		{
			return false;
		}
		if (!Copy)
		{
			Copy = MakeUnique<AcTradeSession>();
		}
		FPlatformMisc::MemoryBarrier();
		FMemory::Memcpy(Copy.Get(), &Session, sizeof(AcTradeSession));
		FPlatformMisc::MemoryBarrier();
		if (Session.seq != Seq)
		{
			continue;
		}
		InOutSeq = Seq;
		return DecodeTradeSnapshot(Copy.Get(), Out);
	}
	return false;
}

bool FAcBridgeReader::DecodeTradeSnapshot(const AcTradeSession* Copy, FAcTradeSessionState& Out)
{
	if (Copy->schema != AC_TRADE_SCHEMA)
	{
		return false;
	}
	FAcTradeSessionState Tmp;
	Tmp.bValid = (Copy->flags & AC_TRADE_SESSION_VALID) != 0u;
	Tmp.BridgeEpoch = Copy->bridge_epoch;
	Tmp.SessionGeneration = Copy->session_generation;
	Tmp.LastRequestSeq = Copy->last_request_seq;
	Tmp.LastResult = Copy->last_result;
	Tmp.LastRefusal = Copy->last_refusal;
	const bool bOpen = Tmp.bValid && (Copy->flags & AC_TRADE_SESSION_OPEN) != 0u;
	// An open trade names its partner and fits its lists; a malformed one reads as no trade.
	if (bOpen && Copy->partner_iid != 0u && Copy->self_count <= AC_TRADE_MAX_ITEMS &&
		Copy->partner_count <= AC_TRADE_MAX_ITEMS &&
		CopyTradeList(Copy->self_items, Copy->self_count, Tmp.SelfItems) &&
		CopyTradeList(Copy->partner_items, Copy->partner_count, Tmp.PartnerItems))
	{
		Tmp.bOpen = true;
		Tmp.bInitiator = (Copy->flags & AC_TRADE_SESSION_INITIATOR) != 0u;
		Tmp.bAccepted = (Copy->flags & AC_TRADE_SESSION_ACCEPTED) != 0u;
		Tmp.bPartnerAccepted = (Copy->flags & AC_TRADE_SESSION_PARTNER_ACCEPTED) != 0u;
		Tmp.bSelfOverflow = (Copy->flags & AC_TRADE_SESSION_SELF_OVERFLOW) != 0u;
		Tmp.bPartnerOverflow = (Copy->flags & AC_TRADE_SESSION_PARTNER_OVERFLOW) != 0u;
		Tmp.PartnerIid = Copy->partner_iid;
		Tmp.PartnerName = AcCopyInlineName(Copy->partner_name, AC_INVENTORY_NAME_MAX);
	}
	else
	{
		Tmp.SelfItems.Reset();
		Tmp.PartnerItems.Reset();
	}
	Out = MoveTemp(Tmp);
	return true;
}
