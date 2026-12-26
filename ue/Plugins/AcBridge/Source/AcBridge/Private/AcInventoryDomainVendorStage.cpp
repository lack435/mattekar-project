#include "AcInventoryDomain.h"

#include "AcBridgeInput.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcNativeCommerceCommands.h"
#include "AcRetailEnvPanelDomain.h"
#include "AcUiModel.h"
#include "HAL/PlatformTime.h"

UAcBridgeInput* UAcInventoryDomain::GetNativeVendorInput() const
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	return Input && Input->UsesNativeGameplayInput() ? Input : nullptr;
}

bool UAcInventoryDomain::ReadNativeVendorStage(const FAcUiVendor& View, FAcNativeVendorStageView& InOut) const
{
	const UAcBridgeInput* Input = GetNativeVendorInput();
	return Input && View.bActive && View.bComplete &&
		Input->CopyNativeVendorStage(static_cast<uint32>(Model->GetPlayerEpoch()), InOut) &&
		InOut.VendorId == View.VendorIid && InOut.Generation == static_cast<uint32>(View.SessionGeneration);
}

void UAcInventoryDomain::AdoptNativeVendorStage(const FAcNativeVendorStageView& Stage)
{
	NativeVendorStageRevision = Stage.Revision;
	NativeVendorSplitSourceId = Stage.SplitSourceId;
	if (bNativeVendorSplitNotice && !NativeVendorSplitSourceId)
	{
		bNativeVendorSplitNotice = false;
		if (Vendor.Status.State == EAcVendorTransactionState::Idle)
		{
			Vendor.Status = {};
		}
	}
}

void UAcInventoryDomain::RefreshNativeVendorStage()
{
	if (!Model || !GetNativeVendorInput())
	{
		return;
	}
	const FAcUiVendor View = Model->GetVendor();
	FAcNativeVendorStageView Stage;
	Stage.VendorId = static_cast<uint32>(View.VendorIid);
	Stage.Generation = static_cast<uint32>(View.SessionGeneration);
	Stage.Revision = NativeVendorStageRevision;
	if (ReadNativeVendorStage(View, Stage))
	{
		AdoptNativeVendorStage(Stage);
		Model->UpdateNativeVendorStage(Stage, true);
	}
}

bool UAcInventoryDomain::EditNativeVendorStage(EAcNativeVendorStageEdit Kind, int64 Iid, bool bSell,
	int64 Quantity, uint32 SplitSlot)
{
	if (Iid < 0 || Iid > MAX_uint32 || Quantity < 0 || Quantity > MAX_uint32)
	{
		return false;
	}
	FAcNativeVendorStageEdit Edit;
	Edit.Kind = Kind;
	Edit.ItemId = static_cast<uint32>(Iid);
	Edit.Quantity = static_cast<uint32>(Quantity);
	Edit.bSell = bSell;
	Edit.bReplaceSplitSource = bSell;
	Edit.SplitSlot = SplitSlot;
	return SendNativeVendorStageEdit(Edit) != 0;
}

uint64 UAcInventoryDomain::SendNativeVendorStageEdit(FAcNativeVendorStageEdit& InOutEdit)
{
	UAcBridgeInput* Input = GetNativeVendorInput();
	const FAcUiVendor View = Model->GetVendor();
	if (!Input || !NativeVendorStageRevision || !View.bActive || !View.bComplete ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return 0;
	}
	InOutEdit.VendorId = static_cast<uint32>(View.VendorIid);
	InOutEdit.Generation = static_cast<uint32>(View.SessionGeneration);
	InOutEdit.Revision = NativeVendorStageRevision;
	const uint64 AcceptedRevision = Input->EditNativeVendorStage(static_cast<uint32>(Model->GetPlayerEpoch()), InOutEdit);
	RefreshNativeVendorStage();
	return AcceptedRevision;
}

bool UAcInventoryDomain::StageNativeVendorItem(int64 Iid, bool bSell, int64 Quantity)
{
	int64 StagedQuantity = 0;
	uint32 SplitSlot = 0;
	const bool bPartialSale = bSell && Model->IsPartialVendorSell(Iid, Quantity);
	if (bPartialSale)
	{
		FAcUiInventoryItem Owned;
		if (!CanStageVendorSellNow() || !Model->CanStageVendorItem(Iid, true) ||
			!Model->FindItem(Iid, Owned) || Owned.bWielded || Owned.ParentIid <= 0 || Quantity >= Owned.StackSize)
		{
			return false;
		}
		StagedQuantity = Quantity;
		SplitSlot = static_cast<uint32>(Model->GetItemSlotCount(Owned.ParentIid));
	}
	else if (!Model->FindStageableVendorItem(Iid, bSell, Quantity, StagedQuantity))
	{
		return false;
	}
	if (!EditNativeVendorStage(EAcNativeVendorStageEdit::Set, Iid, bSell, StagedQuantity, SplitSlot))
	{
		return false;
	}
	Vendor.Status = {};
	if (bPartialSale && NativeVendorSplitSourceId == Iid)
	{
		bNativeVendorSplitNotice = true;
		Vendor.Status.Message = FText::Format(NSLOCTEXT("MattekarVendor", "Splitting",
			"Splitting off {0} to sell."), FText::AsNumber(StagedQuantity)).ToString();
	}
	return true;
}

bool UAcInventoryDomain::StageVendorBuy(int64 Iid, int64 Quantity)
{
	if (Model == nullptr ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	if (GetNativeVendorInput())
	{
		return StageNativeVendorItem(Iid, false, Quantity);
	}
	if (!Model->StageVendorItem(Iid, false, Quantity))
	{
		return false;
	}
	Vendor.Status = {};
	return true;
}

/** How long a split-off stack for sale is awaited after the split succeeded. */
static constexpr double VendorSplitSaleWaitSeconds = 5.0;

bool UAcInventoryDomain::BeginVendorSplitSale(int64 Iid, int64 Quantity, bool bReplacesStaged)
{
	// Retail's sell list carries each item's whole stack, and the server takes the whole item whatever
	// a line says (#1855), so part of a stack is sold as a stack of its own: split off first, as
	// retail's VendorSellUI_AcceptDragObject does (ItemHolder::AttemptToPlaceInContainer into the
	// stack's own container).
	FAcUiInventoryItem Item;
	if (Model == nullptr || !Model->FindItem(Iid, Item) || Quantity <= 0 || Quantity >= Item.StackSize)
	{
		return false;
	}
	if (Vendor.SplitSale.IsActive())
	{
		Vendor.Status = {};
		Vendor.Status.Message = NSLOCTEXT("MattekarVendor", "SplitBusy",
			"Still splitting a stack to sell. Try again in a moment.").ToString();
		return false;
	}
	// Everything the player owns now: the split-off stack is the one that is new.
	FAcInventoryVendorBehavior::FSplitSale Split;
	for (const FAcUiInventoryItem& Owned : Model->GetItems())
	{
		Split.KnownIids.Add(Owned.Iid);
	}
	const TArray<FAcUiVendorItem> Candidates = Model->GetVendorItems();
	const FAcUiVendorItem* Source = Candidates.FindByPredicate([Iid](const FAcUiVendorItem& Candidate)
	{
		return Candidate.Iid == Iid && (Candidate.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0;
	});
	if (Source != nullptr && (Source->Flags & AC_VENDOR_ITEM_ACCEPTED) == 0)
	{
		// Nothing to split for a vendor that would not buy the part either.
		Vendor.Status = {};
		Vendor.Status.Message = FText::Format(NSLOCTEXT("MattekarVendor", "SplitNotAccepted",
			"The vendor won't buy your {0}."), FText::FromString(Source->Name)).ToString();
		return false;
	}
	if (Source == nullptr || Source->Wcid <= 0 || Item.bWielded || Item.ParentIid <= 0 ||
		!SplitItem(Iid, Item.ParentIid, Model->GetItemSlotCount(Item.ParentIid), static_cast<int32>(Quantity)))
	{
		// Retail: "Cannot split the stack to sell it". Nothing is sent.
		Vendor.Status = {};
		Vendor.Status.Message = NSLOCTEXT("MattekarVendor", "SplitRefused",
			"Couldn't split the stack to sell part of it.").ToString();
		return false;
	}
	Split.Wcid = Source->Wcid;
	Split.ContainerIid = Item.ParentIid;
	Split.SourceStackAfter = Item.StackSize - Quantity;
	Split.RequestId = Model->GetPendingRequestId();
	Split.SourceIid = Iid;
	Split.Quantity = Quantity;
	Split.bReplacesStaged = bReplacesStaged;
	Vendor.SplitSale = MoveTemp(Split);
	Vendor.Status = {};
	Vendor.Status.Message = FText::Format(NSLOCTEXT("MattekarVendor", "Splitting",
		"Splitting off {0} to sell."), FText::AsNumber(Quantity)).ToString();
	return true;
}

void UAcInventoryDomain::HandleVendorSplitResult(const FAcUiInventoryOperationResult& Result)
{
	if (!Vendor.SplitSale.IsActive() || Vendor.SplitSale.bSplit ||
		Result.RequestId != static_cast<int64>(Vendor.SplitSale.RequestId) ||
		Result.Action != AC_INVENTORY_ACTION_SPLIT)
	{
		return;
	}
	if (Result.State == AC_INVENTORY_OPERATION_SUCCEEDED)
	{
		Vendor.SplitSale.bSplit = true;
		Vendor.SplitSale.Deadline = FPlatformTime::Seconds() + VendorSplitSaleWaitSeconds;
		return;
	}
	const bool bTerminal = Result.State == AC_INVENTORY_OPERATION_FAILED ||
		Result.State == AC_INVENTORY_OPERATION_CANCELLED ||
		Result.State == AC_INVENTORY_OPERATION_TIMED_OUT ||
		Result.State == AC_INVENTORY_OPERATION_INDETERMINATE;
	if (bTerminal)
	{
		StopVendorSplitSale(NSLOCTEXT("MattekarVendor", "SplitFailed",
			"Couldn't split the stack to sell part of it."));
	}
}

void UAcInventoryDomain::TickVendorSplitSale()
{
	FAcInventoryVendorBehavior::FSplitSale& Split = Vendor.SplitSale;
	if (!Split.IsActive() || !Split.bSplit || Model == nullptr)
	{
		return;
	}
	// Retail's VendorSellUI_ItemAttributesChanged takes the new object of the split's weenie and size.
	// Here the split's own change must show: the source down by the part, and in the container the split
	// went to a stack of the part's size that nothing owned was when the split was sent, listed by the
	// vendor with the source's weenie. Only a single such stack is staged, so one that arrived from
	// elsewhere meanwhile is never sold in its place.
	FAcUiInventoryItem SourceNow;
	const bool bSourceShrank = Model->FindItem(Split.SourceIid, SourceNow) &&
		SourceNow.StackSize == Split.SourceStackAfter;
	int64 NewIid = 0;
	int32 Matches = 0;
	for (const FAcUiVendorItem& Candidate : bSourceShrank ? Model->GetVendorItems() : TArray<FAcUiVendorItem>())
	{
		FAcUiInventoryItem Owned;
		if ((Candidate.Flags & AC_VENDOR_ITEM_PLAYER_SELL_CANDIDATE) != 0 && Candidate.Wcid == Split.Wcid &&
			Candidate.MaximumQuantity == Split.Quantity && !Split.KnownIids.Contains(Candidate.Iid) &&
			Model->FindItem(Candidate.Iid, Owned) && Owned.ParentIid == Split.ContainerIid &&
			Owned.StackSize == Split.Quantity)
		{
			NewIid = Candidate.Iid;
			++Matches;
		}
	}
	if (Matches != 1)
	{
		if (Matches > 1 || FPlatformTime::Seconds() >= Split.Deadline)
		{
			StopVendorSplitSale(NSLOCTEXT("MattekarVendor", "SplitUnstaged",
				"The stack was split. Put the new stack on your sell list yourself."));
		}
		return;
	}
	const int64 SourceIid = Split.SourceIid;
	const bool bReplacesStaged = Split.bReplacesStaged;
	Split = {};
	Vendor.Status = {};
	if (bReplacesStaged && !Model->GetVendorStage().ContainsByPredicate(
		[SourceIid](const FAcUiVendorStageEntry& Entry) { return Entry.Iid == SourceIid && Entry.bSell; }))
	{
		// The player took the whole stack's line off meanwhile: the part is not put back in its place.
		return;
	}
	if (!Model->StageVendorItem(NewIid, true, 0))
	{
		// ACE builds the split stack from its weenie, so a stack the vendor would not buy stays unsold.
		Vendor.Status.Message = NSLOCTEXT("MattekarVendor", "SplitNotBought",
			"The vendor won't buy the stack you split off.").ToString();
		return;
	}
	if (bReplacesStaged)
	{
		Model->UnstageVendorItem(SourceIid, true);
	}
}

void UAcInventoryDomain::StopVendorSplitSale(const FText& Message)
{
	Vendor.SplitSale = {};
	Vendor.Status = {};
	Vendor.Status.Message = Message.ToString();
}

bool UAcInventoryDomain::StageVendorSell(int64 Iid, int64 Quantity)
{
	if (Model == nullptr ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	if (GetNativeVendorInput())
	{
		return StageNativeVendorItem(Iid, true, Quantity);
	}
	if (Model->IsPartialVendorSell(Iid, Quantity))
	{
		return BeginVendorSplitSale(Iid, Quantity, false);
	}
	if (!Model->StageVendorItem(Iid, true, Quantity))
	{
		return false;
	}
	Vendor.Status = {};
	return true;
}

bool UAcInventoryDomain::CanStageVendorSellNow() const
{
	if (Model == nullptr || !Model->IsValid() || !Model->IsComplete() ||
		Model->IsOperationPending() || NativeVendorSplitSourceId ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	const FAcUiVendor VendorView = Model->GetVendor();
	return VendorView.bActive && VendorView.bValid && VendorView.bComplete;
}

bool UAcInventoryDomain::CanStageVendorSellSelection(const TArray<int64>& SelectedIids) const
{
	if (!CanStageVendorSellNow())
	{
		return false;
	}
	return SelectedIids.ContainsByPredicate([this](int64 Iid) { return Model->CanStageVendorItem(Iid, true); });
}

int32 UAcInventoryDomain::StageVendorSellSelection(
	const TArray<int64>& SelectedIids)
{
	if (!CanStageVendorSellNow())
	{
		return 0;
	}
	if (GetNativeVendorInput())
	{
		int32 Staged = 0;
		TSet<int64> Unique;
		for (const int64 Iid : SelectedIids)
		{
			bool bAlreadySeen = false;
			Unique.Add(Iid, &bAlreadySeen);
			if (!bAlreadySeen && StageNativeVendorItem(Iid, true, 0))
			{
				++Staged;
			}
		}
		return Staged;
	}
	const int32 Staged = Model->StageVendorItems(SelectedIids, true);
	if (Staged > 0)
	{
		Vendor.Status = {};
	}
	return Staged;
}

static constexpr double GAcVendorDropSeconds = 60.0;

void UAcInventoryDomain::SellDroppedItem(int64 VendorIid, int64 Iid)
{
	if (!Model || VendorIid <= 0 || Iid <= 0)
	{
		return;
	}
	const FAcUiVendor View = Model->GetVendor();
	const int64 OpenVendorIid = View.bActive ? View.VendorIid : 0;
	VendorDrop = {VendorIid, Iid, OpenVendorIid, FPlatformTime::Seconds() + GAcVendorDropSeconds};
	if (OpenVendorIid != VendorIid)
	{
		SendClientObjectCommand(AC_USE_VERB_USE, VendorIid);
	}
	TickVendorDrop();
}

void UAcInventoryDomain::TickVendorDrop()
{
	if (!VendorDrop.IsActive() || !Model)
	{
		return;
	}
	if (FPlatformTime::Seconds() >= VendorDrop.Deadline)
	{
		VendorDrop = {};
		return;
	}
	const FAcUiVendor View = Model->GetVendor();
	if (View.bActive && View.VendorIid == VendorDrop.VendorIid)
	{
		if (!CanStageVendorSellNow())
		{
			return;
		}
		const int64 Iid = VendorDrop.Iid;
		VendorDrop = {};
		if (UAcRetailEnvPanelDomain* Panel = Subsystem ? Subsystem->GetDomain<UAcRetailEnvPanelDomain>() : nullptr)
		{
			Panel->ShowVendorSelling();
		}
		const FString Refusal = Model->GetRetailSellRefusal(Iid);
		const int32 Staged = Refusal.IsEmpty() ? StageVendorSellSelection({Iid}) : 0;
		UE_LOG(LogAcInventory, Log, TEXT("Inventory: item 0x%08X dropped on vendor 0x%08X staged=%d"),
			static_cast<uint32>(Iid), static_cast<uint32>(View.VendorIid), Staged);
		if (!Staged && UiModel && !Model->IsStagedForSale(Iid))
		{
			UiModel->ShowLocalNotice(Refusal.IsEmpty() ? TEXT("You cannot sell that here") : Refusal);
		}
		return;
	}
	// Retail forgets the item whichever vendor opens.
	if (View.bActive && View.VendorIid != VendorDrop.PriorVendorIid)
	{
		VendorDrop = {};
	}
}

bool UAcInventoryDomain::AdjustVendorStage(
	int64 Iid, bool bSell, int64 Quantity)
{
	if (Model == nullptr ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	if (GetNativeVendorInput())
	{
		return Quantity > 0 ? StageNativeVendorItem(Iid, bSell, Quantity) : UnstageVendorItem(Iid, bSell);
	}
	if (bSell && Quantity > 0 && Model->IsPartialVendorSell(Iid, Quantity))
	{
		// Down to part of the stack: the part, split off, takes the whole stack's line.
		return BeginVendorSplitSale(Iid, Quantity, true);
	}
	if (!Model->AdjustVendorStage(Iid, bSell, Quantity))
	{
		return false;
	}
	Vendor.Status = {};
	return true;
}

bool UAcInventoryDomain::UnstageVendorItem(int64 Iid, bool bSell)
{
	if (Model == nullptr ||
		Vendor.Status.State == EAcVendorTransactionState::Running)
	{
		return false;
	}
	if (GetNativeVendorInput())
	{
		if (!EditNativeVendorStage(EAcNativeVendorStageEdit::Remove, Iid, bSell))
		{
			return false;
		}
		Vendor.Status = {};
		return true;
	}
	// Taking the stack being split off the list takes the part's line with it.
	const bool bCancelsSplit = bSell && Vendor.SplitSale.IsActive() && Vendor.SplitSale.SourceIid == Iid;
	if (bCancelsSplit)
	{
		Vendor.SplitSale = {};
	}
	if (!Model->UnstageVendorItem(Iid, bSell) && !bCancelsSplit)
	{
		return false;
	}
	Vendor.Status = {};
	return true;
}

void UAcInventoryDomain::RemoveRetailVendorLine(int64 Iid, bool bSell)
{
	if (!Model)
	{
		return;
	}
	const TArray<FAcUiVendorStageEntry> Lines = Model->GetVendorStage();
	const FAcUiVendorStageEntry* Line = Lines.FindByPredicate([Iid, bSell](const FAcUiVendorStageEntry& Entry)
	{
		return Entry.Iid == Iid && Entry.bSell == bSell;
	});
	if (UnstageVendorItem(Iid, bSell) && UiModel && Line && !Line->Name.IsEmpty())
	{
		UiModel->ShowLocalNotice(FString::Printf(TEXT("Removing %s from shopping list"), *Line->Name));
	}
}

bool UAcInventoryDomain::HandleRetailStagedVendorShortcut(int64 Iid, bool bPickUp) const
{
	if (!Model)
	{
		return false;
	}
	const FAcUiVendor VendorView = Model->GetVendor();
	FAcUiVendorItem Good;
	if (!VendorView.bValid || !VendorView.bComplete || !Model->FindVendorGoods(Iid, Good) ||
		!Model->GetVendorStage().ContainsByPredicate([Iid](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.Iid == Iid && !Entry.bSell;
		}))
	{
		return false;
	}
	// Use on the vendor's own goods is silent. Move to Inventory refuses without buying.
	if (bPickUp && UiModel)
	{
		UiModel->ShowLocalNotice(TEXT("Not all the items are avaliable."));
		UiModel->ShowLocalNotice(FString::Printf(TEXT("The %s can't be put in the container"), *Good.Name));
	}
	return true;
}

void UAcInventoryDomain::ClearVendorStage()
{
	if (Model != nullptr &&
		Vendor.Status.State != EAcVendorTransactionState::Running)
	{
		// A part of a stack on its way to the list goes too (the split itself stays done).
		if (GetNativeVendorInput())
		{
			if (EditNativeVendorStage(EAcNativeVendorStageEdit::ClearBoth))
			{
				Vendor.Status = {};
			}
			return;
		}
		Vendor.SplitSale = {};
		Model->ClearVendorStage();
		Vendor.Status = {};
	}
}

void UAcInventoryDomain::ClearVendorSide(bool bSell, const TArray<int64>& RetailLines)
{
	if (Model && GetNativeVendorInput())
	{
		if (EditNativeVendorStage(bSell ? EAcNativeVendorStageEdit::ClearSell : EAcNativeVendorStageEdit::ClearBuy))
		{
			Vendor.Status = {};
		}
		return;
	}
	for (const int64 Iid : RetailLines)
	{
		UnstageVendorItem(Iid, bSell);
	}
}

void UAcInventoryDomain::BuyVendorItemNow(int64 Iid, int64 Quantity)
{
	if (!Model)
	{
		return;
	}
	// BuySingleItem: a good already on the list goes at its staged quantity.
	if (Model->GetVendorStage().ContainsByPredicate([Iid](const FAcUiVendorStageEntry& Entry)
		{
			return Entry.Iid == Iid && !Entry.bSell;
		}))
	{
		CommitVendorLines(EAcVendorCommitSides::BuyOnly, Iid);
		return;
	}
	if (Quantity <= 0)
	{
		return;
	}
	if (UAcBridgeInput* Input = GetNativeVendorInput())
	{
		int64 StagedQuantity = 0;
		if (!Model->FindStageableVendorItem(Iid, false, Quantity, StagedQuantity))
		{
			return;
		}
		const uint32 Epoch = static_cast<uint32>(Model->GetPlayerEpoch());
		FAcNativeVendorStageEdit Edit;
		Edit.Kind = EAcNativeVendorStageEdit::AddBuy;
		Edit.ItemId = static_cast<uint32>(Iid);
		Edit.Quantity = static_cast<uint32>(StagedQuantity);
		const uint64 RowRevision = SendNativeVendorStageEdit(Edit);
		if (!RowRevision)
		{
			return;
		}
		Vendor.Status = {};
		if (NativeVendorStageRevision != RowRevision)
		{
			StopVendorTransaction(EAcVendorTransactionState::Failed, NSLOCTEXT("MattekarVendor", "TradeStale",
				"The vendor's goods changed first. Check your lists and try again.").ToString());
		}
		else if (CommitVendorLines(EAcVendorCommitSides::BuyOnly, Iid))
		{
			return;
		}
		// Undo our row within its original acquisition. Other edits can advance the
		// stage without changing this row, and a plugin can also replace the row itself.
		Edit.Kind = EAcNativeVendorStageEdit::RemoveBuyIfUnchanged;
		Edit.Revision = RowRevision;
		Input->EditNativeVendorStage(Epoch, Edit);
		RefreshNativeVendorStage();
	}
	else if (StageVendorBuy(Iid, Quantity) && !CommitVendorLines(EAcVendorCommitSides::BuyOnly, Iid))
	{
		Model->UnstageVendorItem(Iid, false);
	}
}
