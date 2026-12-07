#include "AcNativeSessionWorker.h"

#include "AcNativeDecalChannel.h"
#include "Misc/ScopeLock.h"

AcDecal::EResult FAcNativeSessionWorker::MakeDecalInventoryIntent(const AcDecal::FRequest& Request,
	AcCore::FInventoryIntent& OutIntent) const
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	OutIntent = {};
	if (Request.Action == EAction::AutoWield)
	{
		// Side 0 wields at the item's own location; side 1 is the off hand (re/wire/decal-vtank-auto-wield.md).
		if (!Request.First || Request.Second > 1 || Request.Third || Request.ConfirmationRecord || Request.Quantity ||
			Request.AutoStack)
		{
			return EResult::InvalidArgument;
		}
		static constexpr uint32 OffHandLocation = 0x00200000u;
		OutIntent.Kind = Request.Second ? AcCore::EInventoryIntent::WieldSlot : AcCore::EInventoryIntent::Wield;
		OutIntent.ItemId = Request.First;
		OutIntent.Slot = Request.Second ? OffHandLocation : 0;
		return EResult::Succeeded;
	}
	const bool bDrop = Request.Action == EAction::DropItem;
	if (!bDrop && Request.Action != EAction::MoveItem && Request.Action != EAction::MergeStack &&
		Request.Action != EAction::GiveItem)
	{
		return EResult::Unsupported;
	}
	if (!Request.First || (bDrop ? Request.Second != 0 : Request.Second == 0) || Request.ConfirmationRecord ||
		Request.AutoStack > 1 ||
		(Request.Action != EAction::MoveItem && (Request.Third || Request.AutoStack)))
	{
		return EResult::InvalidArgument;
	}
	if (!Request.Quantity || Request.Quantity > static_cast<uint32>(MAX_int32))
	{
		return EResult::Refused;
	}
	OutIntent.ItemId = Request.First;
	OutIntent.Quantity = Request.Quantity;
	if (bDrop)
	{
		OutIntent.Kind = AcCore::EInventoryIntent::Drop;
		// A repeat on a grounded item returns normally without an inventory request.
		return WorldState.IsItemOwned(Request.First) ? EResult::Succeeded : EResult::Refused;
	}
	if (Request.Action == EAction::GiveItem)
	{
		OutIntent.Kind = AcCore::EInventoryIntent::Give;
		OutIntent.TargetId = Request.Second;
		return EResult::Succeeded;
	}
	if (Request.Action == EAction::MergeStack)
	{
		OutIntent.Kind = AcCore::EInventoryIntent::Merge;
		OutIntent.TargetId = Request.Second;
		return EResult::Succeeded;
	}
	OutIntent.Kind = AcCore::EInventoryIntent::SplitToContainer;
	OutIntent.DestinationId = Request.Second;
	OutIntent.Slot = Request.Third;
	if (!Request.AutoStack)
	{
		return EResult::Succeeded;
	}
	if (WorldState.GetObjects().count(Request.First) == 0)
	{
		return EResult::Refused;
	}
	if (const uint32 Target = AcCore::FindStackForAutoMerge(WorldState, Request.First, Request.Second, Request.Quantity))
	{
		OutIntent.Kind = AcCore::EInventoryIntent::Merge;
		OutIntent.TargetId = Target;
		OutIntent.DestinationId = 0;
		OutIntent.Slot = 0;
	}
	return EResult::Succeeded;
}

void FAcNativeSessionWorker::HandleDecalInventory(const AcDecal::FRequest& Request, uint64 Ticket, double Now)
{
	AcCore::FInventoryIntent Intent{};
	AcDecal::EResult Result = AcDecal::EResult::Unavailable;
	{
		FScopeLock Lock(&UpdateMutex);
		Result = MakeDecalInventoryIntent(Request, Intent);
	}
	if (Result != AcDecal::EResult::Succeeded)
	{
		Decal->Reply(Ticket, Result);
		return;
	}
	SendDecalInventory(Intent, Ticket, Now, Request.Action == AcDecal::EAction::AutoWield);
}

void FAcNativeSessionWorker::SendDecalInventory(const AcCore::FInventoryIntent& Intent, uint64 Ticket, double Now,
	bool bReplyOnSend)
{
	{
		FScopeLock Lock(&UpdateMutex);
		if (bInventoryQueued || bUseDoneUncertain || bCloseRequested.load())
		{
			Decal->Reply(Ticket, AcDecal::EResult::Busy);
			return;
		}
		bInventoryQueued = true;
	}
	DecalInventoryTicket = Ticket;
	bDecalInventoryRepliesOnSend = bReplyOnSend;
	SendInventory(FAcNativeInventoryCommand{Intent, 0}, Now);
}
