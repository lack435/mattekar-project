#include "AcNativeSessionWorker.h"

#include "AcCore/AcVendorTradeGameplay.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <algorithm>

static const AcCore::FItemProfile* FindVendorStock(const AcCore::FVendorInfo& Vendor, uint32 ItemId)
{
	const auto Found = std::find_if(Vendor.Items.begin(), Vendor.Items.end(), [ItemId](const AcCore::FItemProfile& Item)
	{
		return Item.ItemId == ItemId;
	});
	return Found != Vendor.Items.end() && Found->Description ? &*Found : nullptr;
}

bool FAcNativeSessionWorker::SyncDecalVendorLocked(double Now)
{
	if (DecalVendorStage.VendorId != Vendor.Id || DecalVendorStage.Generation != Vendor.Generation)
	{
		const uint64 Revision = DecalVendorStage.Revision + 1;
		DecalVendorStage = {};
		DecalVendorStage.VendorId = Vendor.Id;
		DecalVendorStage.Generation = Vendor.Generation;
		DecalVendorStage.Revision = Revision;
	}
	if (DecalVendorStage.SplitSourceId && Now >= DecalVendorStage.SplitDeadline)
	{
		DecalVendorStage.SplitSourceId = 0;
		++DecalVendorStage.Revision;
	}
	return Vendor.Id && WorldState.GetVendor() && WorldState.GetVendor()->VendorId == Vendor.Id;
}

void FAcNativeSessionWorker::StageDecalVendorSplitLocked(uint32 SourceId, uint32 ItemId, double Now)
{
	if (SyncDecalVendorLocked(Now) && DecalVendorStage.SplitSourceId == SourceId &&
		WorldState.IsItemOwned(ItemId))
	{
		if (DecalVendorStage.bReplaceSplitSource)
		{
			DecalVendorStage.SellItems.RemoveAll([SourceId](const FAcNativeVendorStageLine& Line)
			{
				return Line.ItemId == SourceId;
			});
		}
		DecalVendorStage.SellItems.Add({ItemId, StackSelection.SplitAmount, ++DecalVendorStage.Revision});
		DecalVendorStage.SplitSourceId = 0;
	}
}

bool FAcNativeSessionWorker::CopyVendorStage(FAcNativeVendorStageView& InOut)
{
	FScopeLock Lock(&UpdateMutex);
	if (!SyncDecalVendorLocked(FPlatformTime::Seconds()) || Update.Phase != EAcNativeSessionPhase::InWorld)
	{
		return false;
	}
	if (InOut.VendorId == Vendor.Id && InOut.Generation == Vendor.Generation &&
		InOut.Revision == DecalVendorStage.Revision)
	{
		return false;
	}
	InOut = DecalVendorStage;
	return true;
}

void FAcNativeSessionWorker::ClearVendorStageLocked(bool bBuy, bool bSell)
{
	if ((bBuy && !DecalVendorStage.BuyItems.IsEmpty()) ||
		(bSell && (!DecalVendorStage.SellItems.IsEmpty() || DecalVendorStage.SplitSourceId)))
	{
		++DecalVendorStage.Revision;
	}
	if (bBuy)
	{
		DecalVendorStage.BuyItems.Reset();
	}
	if (bSell)
	{
		DecalVendorStage.SellItems.Reset();
		DecalVendorStage.SplitSourceId = 0; // Clearing does not undo an already-sent split.
	}
}

bool FAcNativeSessionWorker::CanSetVendorBuyLineLocked(uint32 ItemId, int64 Quantity) const
{
	const AcCore::FItemProfile* Stock = FindVendorStock(*WorldState.GetVendor(), ItemId);
	constexpr int64 MaximumBuyLineQuantity = 5000; // Stock vendor-list cap.
	return Stock && Quantity > 0 && Quantity <= MaximumBuyLineQuantity &&
		(Stock->Amount < 0 || Quantity <= Stock->Amount);
}

bool FAcNativeSessionWorker::SetVendorBuyLineLocked(uint32 ItemId, int64 Quantity)
{
	if (!CanSetVendorBuyLineLocked(ItemId, Quantity))
	{
		return false;
	}
	FAcNativeVendorStageLine* Existing = DecalVendorStage.BuyItems.FindByPredicate([ItemId](const FAcNativeVendorStageLine& Line)
	{
		return Line.ItemId == ItemId;
	});
	if (!Existing)
	{
		Existing = &DecalVendorStage.BuyItems.AddDefaulted_GetRef();
	}
	if (Existing->Quantity != Quantity)
	{
		*Existing = {ItemId, static_cast<uint32>(Quantity), ++DecalVendorStage.Revision};
	}
	return true;
}

AcDecal::EResult FAcNativeSessionWorker::SetVendorSellLineLocked(uint32 ItemId, uint32 Quantity, uint32 SplitSlot,
	bool bReplace, double Now)
{
	using AcDecal::EResult;
	const auto Object = WorldState.GetObjects().find(ItemId);
	if (Object == WorldState.GetObjects().end() || !Quantity || Quantity > AcCore::MaxVendorOrderAmount)
	{
		return EResult::Refused;
	}
	const AcCore::FPublicWeenieDesc& Item = Object->second.Description.Weenie;
	const uint32 Count = AcCore::GetVendorStackCount(WorldState, ItemId, Item);
	if (Quantity > Count || Count > AcCore::MaxVendorOrderAmount)
	{
		return EResult::Refused;
	}
	const AcCore::FVendorInfo& Profile = *WorldState.GetVendor();
	AcCore::FVendorOrder Order{};
	Order.VendorId = Vendor.Id;
	AcCore::FItemProfile& Line = Order.Items.emplace_back();
	Line.ItemId = ItemId;
	Line.Amount = static_cast<int32>(Count);
	const uint32 Quote = AcCore::QuoteVendorItem(Profile, Item, Count, Count, true);
	if (AcCore::CheckVendorOrder(WorldState, Order, Quote, true) != AcCore::EVendorRefusal::None)
	{
		return EResult::Refused;
	}
	FAcNativeVendorStageLine* Existing = DecalVendorStage.SellItems.FindByPredicate([ItemId](const FAcNativeVendorStageLine& Row)
	{
		return Row.ItemId == ItemId;
	});
	if (Existing && !bReplace)
	{
		return EResult::Succeeded;
	}
	if (Quantity == Count)
	{
		if (!Existing)
		{
			DecalVendorStage.SellItems.Add({ItemId, Count, ++DecalVendorStage.Revision});
		}
		else if (Existing->Quantity != Count)
		{
			*Existing = {ItemId, Count, ++DecalVendorStage.Revision};
		}
		return EResult::Succeeded;
	}
	if (IsInventoryBusyLocked() || DecalVendorStage.SplitSourceId)
	{
		return EResult::Busy;
	}
	const auto Placement = WorldState.GetItems().find(ItemId);
	AcCore::FInventoryIntent Intent{};
	Intent.Kind = AcCore::EInventoryIntent::SplitToContainer;
	Intent.ItemId = ItemId;
	Intent.DestinationId = Placement == WorldState.GetItems().end() ? 0 : Placement->second.ParentId;
	Intent.Quantity = Quantity;
	Intent.Slot = SplitSlot;
	const AcCore::FInventoryDecision Decision = AcCore::PlanInventoryAction(WorldState, Intent,
		ExternalContainer.GetOpenId(), &Salvage);
	if (Decision.Refusal != AcCore::EInventoryRefusal::None ||
		Decision.Type != AcCore::EInventoryActionType::SplitToContainer)
	{
		return EResult::Refused;
	}
	if (GameplayCommands.Enqueue(FAcNativeInventoryCommand{Intent, 0}) != EAcNativeGameplayResult::Queued)
	{
		return EResult::Busy;
	}
	ChangeSelectionLocked(ItemId);
	DecalVendorStage.SplitSourceId = ItemId;
	DecalVendorStage.SplitDeadline = Now + InventoryResponseSeconds;
	DecalVendorStage.bReplaceSplitSource = bReplace;
	++DecalVendorStage.Revision;
	HoldInventoryLocked();
	return EResult::Succeeded;
}

uint64 FAcNativeSessionWorker::EditVendorStage(const FAcNativeVendorStageEdit& Edit)
{
	FScopeLock Lock(&UpdateMutex);
	const double Now = FPlatformTime::Seconds();
	const bool bMatchBuyRow = Edit.Kind == EAcNativeVendorStageEdit::RemoveBuyIfUnchanged;
	if (bCloseRequested.load() || Update.Phase != EAcNativeSessionPhase::InWorld ||
		!SyncDecalVendorLocked(Now) || Vendor.Id != Edit.VendorId ||
		Vendor.Generation != Edit.Generation || !Edit.Revision ||
		(!bMatchBuyRow && DecalVendorStage.Revision != Edit.Revision))
	{
		return 0;
	}
	switch (Edit.Kind)
	{
	case EAcNativeVendorStageEdit::AddBuy:
		if (!CanSetVendorBuyLineLocked(Edit.ItemId, Edit.Quantity) ||
			DecalVendorStage.BuyItems.ContainsByPredicate([&Edit](const FAcNativeVendorStageLine& Line)
			{
				return Line.ItemId == Edit.ItemId;
			}))
		{
			return 0;
		}
		DecalVendorStage.BuyItems.Add({Edit.ItemId, Edit.Quantity, ++DecalVendorStage.Revision, true});
		return DecalVendorStage.Revision;
	case EAcNativeVendorStageEdit::Set:
		if (!Edit.bSell)
		{
			return SetVendorBuyLineLocked(Edit.ItemId, Edit.Quantity) ? DecalVendorStage.Revision : 0;
		}
		return SetVendorSellLineLocked(Edit.ItemId, Edit.Quantity, Edit.SplitSlot, Edit.bReplaceSplitSource, Now) ==
			AcDecal::EResult::Succeeded ? DecalVendorStage.Revision : 0;
	case EAcNativeVendorStageEdit::RemoveBuyIfUnchanged:
	case EAcNativeVendorStageEdit::Remove:
	{
		const bool bSell = Edit.bSell && !bMatchBuyRow;
		TArray<FAcNativeVendorStageLine>& Lines = bSell ? DecalVendorStage.SellItems : DecalVendorStage.BuyItems;
		const bool bRemoved = Lines.RemoveAll([&Edit, bMatchBuyRow](const FAcNativeVendorStageLine& Line)
		{
			return Line.ItemId == Edit.ItemId && (!bMatchBuyRow || Line.Revision == Edit.Revision);
		}) != 0;
		const bool bCancelled = bSell && DecalVendorStage.SplitSourceId == Edit.ItemId && Edit.ItemId;
		if (bCancelled)
		{
			DecalVendorStage.SplitSourceId = 0;
		}
		if (bRemoved || bCancelled)
		{
			return ++DecalVendorStage.Revision;
		}
		return 0;
	}
	case EAcNativeVendorStageEdit::ClearBuy:
	case EAcNativeVendorStageEdit::ClearSell:
	case EAcNativeVendorStageEdit::ClearBoth:
		ClearVendorStageLocked(Edit.Kind != EAcNativeVendorStageEdit::ClearSell,
			Edit.Kind != EAcNativeVendorStageEdit::ClearBuy);
		return DecalVendorStage.Revision;
	case EAcNativeVendorStageEdit::ReplaceBuy:
		if (Edit.BuyLines.ContainsByPredicate([this](const FAcNativeVendorStageLine& Line)
			{
				return !CanSetVendorBuyLineLocked(Line.ItemId, Line.Quantity);
			}))
		{
			return 0;
		}
		ClearVendorStageLocked(true, false);
		for (const FAcNativeVendorStageLine& Line : Edit.BuyLines)
		{
			SetVendorBuyLineLocked(Line.ItemId, Line.Quantity);
		}
		return DecalVendorStage.Revision;
	}
	return 0;
}

bool FAcNativeSessionWorker::MatchesVendorStageLocked(const FAcNativeVendorCommand& Command) const
{
	if (Vendor.Id != Command.Order.VendorId || Vendor.Generation != Command.SessionGeneration ||
		DecalVendorStage.VendorId != Vendor.Id || DecalVendorStage.Generation != Vendor.Generation ||
		DecalVendorStage.Revision != Command.StageRevision || DecalVendorStage.SplitSourceId)
	{
		return false;
	}
	const TArray<FAcNativeVendorStageLine>& Lines = Command.bSell ? DecalVendorStage.SellItems : DecalVendorStage.BuyItems;
	return !Command.Order.Items.empty() &&
		(!Command.bWholeStageSide || Command.Order.Items.size() == static_cast<size_t>(Lines.Num())) &&
		std::all_of(Command.Order.Items.begin(), Command.Order.Items.end(),
		[&Lines](const AcCore::FItemProfile& Item)
		{
			return Lines.ContainsByPredicate([&Item](const FAcNativeVendorStageLine& Line)
			{
				return Line.ItemId == Item.ItemId && static_cast<int32>(Line.Quantity) == Item.Amount;
			});
		});
}

void FAcNativeSessionWorker::CompleteVendorStageLocked(uint32 ResultState)
{
	if (!PendingStagedVendor)
	{
		return;
	}
	const FAcNativeVendorCommand& Command = *PendingStagedVendor;
	if (Vendor.Id == Command.Order.VendorId && Vendor.Generation == Command.SessionGeneration &&
		DecalVendorStage.VendorId == Vendor.Id && DecalVendorStage.Generation == Vendor.Generation)
	{
		TArray<FAcNativeVendorStageLine>& Lines = Command.bSell ? DecalVendorStage.SellItems : DecalVendorStage.BuyItems;
		const int32 Removed = Lines.RemoveAll([this, &Command, ResultState](const FAcNativeVendorStageLine& Line)
		{
			const bool bTemporaryBuy = Line.bTemporaryBuy && Line.Revision == Command.StageRevision;
			return Line.Revision <= Command.StageRevision &&
				(ResultState == AC_INVENTORY_OPERATION_SUCCEEDED || bTemporaryBuy ||
					(Command.bSell && !WorldState.IsItemOwned(Line.ItemId))) &&
				std::any_of(Command.Order.Items.begin(), Command.Order.Items.end(), [&Line](const AcCore::FItemProfile& Item)
				{
					return Item.ItemId == Line.ItemId;
				});
		});
		if (Removed)
		{
			++DecalVendorStage.Revision;
		}
	}
	PendingStagedVendor.Reset();
}

AcDecal::EResult FAcNativeSessionWorker::HandleDecalVendorSell(const AcDecal::FRequest& Request, double Now)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	const bool bAdd = Request.Action == EAction::VendorSellListAdd;
	if (Request.Second || Request.Third || Request.ConfirmationRecord || Request.AutoStack ||
		(!bAdd && (Request.First || Request.Quantity)))
	{
		return EResult::InvalidArgument;
	}
	FScopeLock Lock(&UpdateMutex);
	if (!SyncDecalVendorLocked(Now))
	{
		return EResult::Refused;
	}
	if (Request.Action == EAction::VendorSellListClear)
	{
		ClearVendorStageLocked(false, true);
		return EResult::Succeeded;
	}
	if (bInventoryQueued || bUseDoneUncertain || DecalVendorStage.SplitSourceId)
	{
		return EResult::Busy;
	}
	FAcNativeVendorCommand Command{};
	Command.Order.VendorId = Vendor.Id;
	Command.SessionGeneration = Vendor.Generation;
	Command.bSell = true;
	Command.bAllowEmptyOrder = true;
	const AcCore::FVendorInfo& Description = *WorldState.GetVendor();
	if (bAdd)
	{
		return SetVendorSellLineLocked(Request.First, Request.Quantity, 0, false, Now);
	}
	uint64 Total = 0;
	for (const FDecalVendorStage::FItem& Row : DecalVendorStage.SellItems)
	{
		const uint32 ItemId = Row.ItemId;
		const auto Object = WorldState.GetObjects().find(ItemId);
		if (Object == WorldState.GetObjects().end())
		{
			return EResult::Refused;
		}
		const AcCore::FPublicWeenieDesc& Item = Object->second.Description.Weenie;
		const uint32 Count = AcCore::GetVendorStackCount(WorldState, ItemId, Item);
		if (Count != Row.Quantity || Count > AcCore::MaxVendorOrderAmount)
		{
			return EResult::Refused;
		}
		Command.Order.Items.emplace_back().ItemId = ItemId;
		Command.Order.Items.back().Amount = static_cast<int32>(Count);
		Total += AcCore::QuoteVendorItem(Description, Item, Count, Count, true);
	}
	if (Total > MAX_uint32)
	{
		return EResult::Refused;
	}
	Command.Quote = static_cast<uint32>(Total);
	if (AcCore::CheckVendorOrder(WorldState, Command.Order, Command.Quote, true, true) != AcCore::EVendorRefusal::None)
	{
		return EResult::Refused;
	}
	if (GameplayCommands.Enqueue(Command) != EAcNativeGameplayResult::Queued)
	{
		return EResult::Busy;
	}
	ClearVendorStageLocked(false, true);
	HoldInventoryLocked();
	return EResult::Succeeded;
}

void FAcNativeSessionWorker::PruneDecalVendorBuyLocked()
{
	const auto& Profile = WorldState.GetVendor();
	if (Profile && DecalVendorStage.VendorId == Vendor.Id && DecalVendorStage.Generation == Vendor.Generation)
	{
		const int32 Removed = DecalVendorStage.BuyItems.RemoveAll([&Profile](const FDecalVendorStage::FItem& Row)
		{
			return !FindVendorStock(*Profile, Row.ItemId);
		});
		if (Removed)
		{
			++DecalVendorStage.Revision;
		}
	}
}

AcDecal::EResult FAcNativeSessionWorker::HandleDecalVendorBuy(const AcDecal::FRequest& Request, double Now)
{
	using AcDecal::EAction;
	using AcDecal::EResult;
	const bool bAdd = Request.Action == EAction::VendorBuyListAdd;
	if (Request.Third || Request.ConfirmationRecord || Request.Quantity || Request.AutoStack ||
		(!bAdd && (Request.First || Request.Second)))
	{
		return EResult::InvalidArgument;
	}
	FScopeLock Lock(&UpdateMutex);
	if (!SyncDecalVendorLocked(Now))
	{
		return EResult::Refused;
	}
	TArray<FDecalVendorStage::FItem>& BuyItems = DecalVendorStage.BuyItems;
	if (Request.Action == EAction::VendorBuyListClear)
	{
		ClearVendorStageLocked(true, false);
		return EResult::Succeeded;
	}
	const AcCore::FVendorInfo& Profile = *WorldState.GetVendor();
	if (bAdd)
	{
		const FAcNativeVendorStageLine* Existing = BuyItems.FindByPredicate([&Request](const FAcNativeVendorStageLine& Row)
		{
			return Row.ItemId == Request.First;
		});
		const int64 Delta = Request.Second ? static_cast<int32>(Request.Second) : 1;
		const int64 Quantity = Delta + (Existing ? Existing->Quantity : 0u);
		return SetVendorBuyLineLocked(Request.First, Quantity) ? EResult::Succeeded : EResult::Refused;
	}
	if (bInventoryQueued || bUseDoneUncertain || DecalVendorStage.SplitSourceId)
	{
		return EResult::Busy;
	}
	FAcNativeVendorCommand Command{};
	Command.Order.VendorId = Vendor.Id;
	Command.Order.CurrencyDataId = Profile.CurrencyDataId;
	Command.SessionGeneration = Vendor.Generation;
	Command.bAllowEmptyOrder = true;
	uint64 Total = 0;
	for (const FDecalVendorStage::FItem& Row : BuyItems)
	{
		const AcCore::FItemProfile* Stock = FindVendorStock(Profile, Row.ItemId);
		if (!Stock)
		{
			return EResult::Refused;
		}
		const AcCore::FPublicWeenieDesc& Item = *Stock->Description;
		const uint32 StackCount = FMath::Max(1u, static_cast<uint32>(Item.StackSize));
		Total += AcCore::QuoteVendorItem(Profile, Item, StackCount, Row.Quantity, false);
		AcCore::FItemProfile& Line = Command.Order.Items.emplace_back();
		Line.ItemId = Row.ItemId;
		Line.Amount = static_cast<int32>(Row.Quantity);
	}
	if (Total > MAX_uint32)
	{
		return EResult::Refused;
	}
	Command.Quote = static_cast<uint32>(Total);
	if (AcCore::CheckVendorOrder(WorldState, Command.Order, Command.Quote, false, true) != AcCore::EVendorRefusal::None)
	{
		return EResult::Refused;
	}
	if (GameplayCommands.Enqueue(Command) != EAcNativeGameplayResult::Queued)
	{
		return EResult::Busy;
	}
	ClearVendorStageLocked(true, false);
	HoldInventoryLocked();
	return EResult::Succeeded;
}
