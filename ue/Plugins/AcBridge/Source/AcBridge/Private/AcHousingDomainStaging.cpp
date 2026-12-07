// The Housing window's payment staging and its one close (ADR 0046 P3-24): retail's slumlord accept
// rule (gmSlumlordUI::DragItemAcceptable, HousePaymentList_NeedsMore, AddContainer) over the player's
// pack, keyed on the marker's profile generation.

#include "AcHousingDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcHousingPaymentRules.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeHousing.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "MattekarHousing"

/** Why one payment item is not taken now (retail's NeedsMore), or empty when it would be. */
static FString NeedsMoreRefusal(const AcHousingPaymentRules::FItemPayment& Payment,
	TConstArrayView<FAcHousingPaymentValue> Requirements, const TMap<int32, int64>& Owed)
{
	const int64 StillOwed = Owed.FindRef(Payment.Wcid);
	if (Payment.bTradeNote ? StillOwed >= Payment.UnitValue : StillOwed > 0)
	{
		return FString();
	}
	if (Payment.bTradeNote && StillOwed > 0)
	{
		return LOCTEXT("NoteTooLarge", "That Trade Note is worth more than is still owed.").ToString();
	}
	const FAcHousingPaymentValue* Row = Requirements.FindByPredicate(
		[&Payment](const FAcHousingPaymentValue& Candidate) { return Candidate.Wcid == Payment.Wcid; });
	const FString Name = Row ? Row->PluralName : FString();
	return Name.IsEmpty() ? LOCTEXT("NothingMoreNeeded", "No more of that is needed.").ToString()
		: FText::Format(LOCTEXT("NoMoreNeeded", "No more {0} are needed."), FText::FromString(Name)).ToString();
}

/** The payment items in a pack, in pack order (its side packs' in turn); worn items are not in a pack. */
static void CollectPackLeaves(const UAcUiInventoryModel& Inventory, int64 ParentIid, TSet<int64>& Visited,
	TArray<FAcUiInventoryItem>& OutLeaves)
{
	if (Visited.Contains(ParentIid))
	{
		return;
	}
	Visited.Add(ParentIid);
	TArray<FAcUiInventoryItem> Children = Inventory.GetChildren(ParentIid);
	Children.Sort([](const FAcUiInventoryItem& A, const FAcUiInventoryItem& B)
	{
		return A.Ordinal != B.Ordinal ? A.Ordinal < B.Ordinal : A.Iid < B.Iid;
	});
	for (const FAcUiInventoryItem& Child : Children)
	{
		if (Child.bWielded)
		{
			continue;
		}
		if (Child.bContainerSlot)
		{
			CollectPackLeaves(Inventory, Child.Iid, Visited, OutLeaves);
			continue;
		}
		OutLeaves.Add(Child);
	}
}

UAcInventoryDomain* UAcHousingDomain::GetInventoryDomain() const
{
	if (TestInventoryDomain)
	{
		return TestInventoryDomain;
	}
	return Subsystem ? Subsystem->GetInventoryDomain() : nullptr;
}

UAcUiInventoryModel* UAcHousingDomain::GetInventoryModel() const
{
	if (TestInventoryDomain)
	{
		return TestInventoryDomain->GetModel();
	}
	return Subsystem ? Subsystem->GetInventoryModel() : nullptr;
}

bool UAcHousingDomain::IsContextPresented() const
{
	if (!Model || !Model->bContextActive || Model->ProfileGeneration <= 0 || Model->MarkerIid == 0)
	{
		return false;
	}
	return !(DismissedProfileGeneration == Model->ProfileGeneration && DismissedBridgeEpoch == Model->BridgeEpoch);
}

bool UAcHousingDomain::IsBuying() const
{
	return Model && Model->ContextOwnerIid == 0;
}

bool UAcHousingDomain::IsPayingForAnother() const
{
	return Model && Model->ContextOwnerIid != 0 && Model->ContextOwnerIid != static_cast<int64>(Model->PlayerIid);
}

FText UAcHousingDomain::GetPaymentConfirmation() const
{
	if (Model && IsBuying() && Model->GetContextHouseType() != 4)
	{
		return LOCTEXT("LandscapeQuestion",
			"When you buy a landscape house like this one, you are restricted from buying another for 30 days. "
			"Are you sure you want to buy this house?");
	}
	if (IsPayingForAnother())
	{
		return LOCTEXT("ProxyQuestion",
			"You are paying maintenance on someone else's house. Are you sure you wish to continue?");
	}
	return FText::GetEmpty();
}

uint32 UAcHousingDomain::GetContextAction() const
{
	return IsBuying() ? AC_HOUSING_ACTION_BUY : AC_HOUSING_ACTION_MAINTENANCE;
}

const TArray<FAcHousingPaymentValue>& UAcHousingDomain::ContextRequirements() const
{
	return IsBuying() ? Model->ContextPurchaseRequirements : Model->ContextMaintenanceRequirements;
}

void UAcHousingDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by a marker's profile; the frame's close, Escape and ac_ui all close it here.
	const TWeakObjectPtr<UAcHousingDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcHousingDomain* Domain = Weak.Get();
		if (!Domain || Domain->CloseForPlayer() == EAcHousingClose::NothingOpen)
		{
			return false;
		}
		Outcome.Via = TEXT("UAcHousingDomain::CloseForPlayer");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("HousingContext"), MoveTemp(Hooks));
}

EAcHousingClose UAcHousingDomain::CloseForPlayer()
{
	if (!IsContextPresented())
	{
		return EAcHousingClose::NothingOpen;
	}
	// Closed until the marker's next profile (the marker used again); a payment in flight keeps its
	// tracking and its result reaches the Property tab and the game's own line.
	DismissedBridgeEpoch = Model->BridgeEpoch;
	DismissedProfileGeneration = Model->ProfileGeneration;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		AcLobbyNativeHousing::Dismiss(*Lobby, Model->BridgeEpoch, static_cast<uint32>(Model->MarkerIid));
	}
	StagedIids.Reset();
	ContextStatus = FText::GetEmpty();
	ContextStatusTone = EAcUiTone::Normal;
	ContextChanged.Broadcast();
	return EAcHousingClose::Closed;
}

void UAcHousingDomain::HandleModelChanged()
{
	ReconcileContext();
	ContextChanged.Broadcast();
}

void UAcHousingDomain::ReconcileContext()
{
	if (!Model || !Model->bContextActive || Model->ProfileGeneration <= 0)
	{
		StagedIids.Reset();
		StagedBridgeEpoch = 0;
		StagedProfileGeneration = 0;
		if (PendingRequestId == 0u)
		{
			ContextStatus = FText::GetEmpty();
			ContextStatusTone = EAcUiTone::Normal;
		}
		return;
	}
	if (Model->BridgeEpoch != StagedBridgeEpoch || Model->ProfileGeneration != StagedProfileGeneration)
	{
		// Each profile notice (the marker used again) starts the payment over, as retail's window does;
		// a payment in flight keeps what it sent until its result settles it.
		if (PendingRequestId == 0u)
		{
			StagedIids.Reset();
		}
		StagedBridgeEpoch = Model->BridgeEpoch;
		StagedProfileGeneration = Model->ProfileGeneration;
	}
}

void UAcHousingDomain::SetContextStatus(const FText& Text, EAcUiTone Tone)
{
	ContextStatus = Text;
	ContextStatusTone = Tone;
}

FString UAcHousingDomain::StagingRefusal() const
{
	if (PendingRequestId != 0u)
	{
		return LOCTEXT("WaitForPayment", "Wait for the last payment to finish.").ToString();
	}
	return FString();
}

bool UAcHousingDomain::PlanStaging(int64 Iid, TArray<int64>& OutStaging, FString& OutReason,
	FAcHousingStageSkips* OutSkips) const
{
	using namespace AcHousingPaymentRules;
	OutStaging = StagedIids;
	OutReason.Reset();
	if (!IsContextPresented())
	{
		return false;
	}
	OutReason = StagingRefusal();
	if (!OutReason.IsEmpty())
	{
		return false;
	}
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (!Inventory || !Inventory->IsValid())
	{
		OutReason = LOCTEXT("PackNotArrived", "Your pack hasn't arrived yet.").ToString();
		return false;
	}
	const TArray<FAcHousingPaymentValue>& Requirements = ContextRequirements();
	const int32 Capacity = static_cast<int32>(AC_HOUSING_MAX_STAGED_ITEMS);
	const FString NoRoom = FText::Format(LOCTEXT("PaymentFull", "A payment holds at most {0} items."),
		FText::AsNumber(AC_HOUSING_MAX_STAGED_ITEMS)).ToString();
	FAcUiInventoryItem Item;
	const bool bMainPack = Iid == static_cast<int64>(Inventory->GetPlayerIid()) && Iid > 0;
	const bool bFound = !bMainPack && Inventory->FindItem(Iid, Item);
	if (!bMainPack && !bFound)
	{
		OutReason = LOCTEXT("PackOnly", "Only items in your pack can pay.").ToString();
		return false;
	}
	if (bMainPack || Item.bContainerSlot)
	{
		// Retail's AddContainer: each item in it that a drop of it would add, in pack order, until
		// everything owed is covered or the payment is full.
		TSet<int64> Visited;
		TArray<FAcUiInventoryItem> Leaves;
		CollectPackLeaves(*Inventory, Iid, Visited, Leaves);
		FAcHousingStageSkips Skips;
		TMap<int32, int64> Owed = ComputeOwed(Requirements, *Inventory, OutStaging);
		const auto Covered = [&Owed]()
		{
			for (const TPair<int32, int64>& Row : Owed)
			{
				if (Row.Value > 0)
				{
					return false;
				}
			}
			return true;
		};
		for (const FAcUiInventoryItem& Leaf : Leaves)
		{
			if (Covered())
			{
				break;
			}
			FItemPayment Payment;
			if (OutStaging.Contains(Leaf.Iid) || !ClassifyItem(Leaf, Requirements, Payment))
			{
				// Already paying, or not a payment at all (not "left out").
				continue;
			}
			if (!NeedsMoreRefusal(Payment, Requirements, Owed).IsEmpty())
			{
				++Skips.NotNeeded;
				continue;
			}
			if (OutStaging.Num() >= Capacity)
			{
				++Skips.NoRoom;
				continue;
			}
			OutStaging.Add(Leaf.Iid);
			Owed = ComputeOwed(Requirements, *Inventory, OutStaging);
		}
		if (OutSkips)
		{
			OutSkips->NotNeeded += Skips.NotNeeded;
			OutSkips->NoRoom += Skips.NoRoom;
		}
		if (OutStaging.Num() > StagedIids.Num())
		{
			return true;
		}
		const FText PackName = bMainPack || Item.Name.IsEmpty() ? LOCTEXT("MainPack", "pack") : FText::FromString(Item.Name);
		OutReason = (Skips.NoRoom > 0 ? FText::FromString(NoRoom)
			: Skips.NotNeeded > 0 ? FText::Format(LOCTEXT("PackNotNeeded", "Nothing more in the {0} is needed."), PackName)
			: FText::Format(LOCTEXT("PackNothing", "Nothing in the {0} can pay for this house."), PackName)).ToString();
		return false;
	}
	if (Item.bWielded)
	{
		OutReason = LOCTEXT("Worn", "Take that off before paying with it.").ToString();
		return false;
	}
	if (OutStaging.Contains(Iid))
	{
		OutReason = LOCTEXT("AlreadyAdded", "That's already added.").ToString();
		return false;
	}
	FItemPayment Payment;
	if (!ClassifyItem(Item, Requirements, Payment))
	{
		OutReason = FText::Format(LOCTEXT("CantPay", "{0} can't pay for this house."),
			FText::FromString(Item.Name)).ToString();
		return false;
	}
	OutReason = NeedsMoreRefusal(Payment, Requirements, ComputeOwed(Requirements, *Inventory, OutStaging));
	if (!OutReason.IsEmpty())
	{
		return false;
	}
	if (OutStaging.Num() >= Capacity)
	{
		OutReason = NoRoom;
		return false;
	}
	OutStaging.Add(Iid);
	return true;
}

bool UAcHousingDomain::CanStage(int64 Iid, FString* OutReason) const
{
	TArray<int64> Planned;
	FString Reason;
	const bool bPlanned = PlanStaging(Iid, Planned, Reason, nullptr);
	if (OutReason)
	{
		*OutReason = Reason;
	}
	return bPlanned && Planned.Num() > StagedIids.Num();
}

bool UAcHousingDomain::CanStageAny(TConstArrayView<int64> Iids) const
{
	for (const int64 Iid : Iids)
	{
		if (CanStage(Iid))
		{
			return true;
		}
	}
	return false;
}

bool UAcHousingDomain::SetItemStaged(int64 Iid, bool bStaged, FString& OutReason, FAcHousingStageSkips* OutSkips)
{
	OutReason.Reset();
	if (bStaged)
	{
		TArray<int64> Planned;
		if (!PlanStaging(Iid, Planned, OutReason, OutSkips))
		{
			return false;
		}
		StagedIids = MoveTemp(Planned);
	}
	else
	{
		if (PendingRequestId != 0u)
		{
			OutReason = LOCTEXT("WaitForPayment", "Wait for the last payment to finish.").ToString();
			return false;
		}
		if (StagedIids.Remove(Iid) == 0)
		{
			return false;
		}
	}
	// A new staging replaces the last payment's word.
	SetContextStatus(FText::GetEmpty(), EAcUiTone::Normal);
	ContextChanged.Broadcast();
	return true;
}

FText UAcHousingDomain::DescribeSkips(const FAcHousingStageSkips& Skips)
{
	TArray<FText> Parts;
	if (Skips.NotNeeded > 0)
	{
		Parts.Add(FText::Format(LOCTEXT("SkipsNotNeeded",
			"{0}|plural(one=One item isn't,other={0} items aren't) needed."), Skips.NotNeeded));
	}
	if (Skips.NoRoom > 0)
	{
		Parts.Add(FText::Format(LOCTEXT("SkipsNoRoom",
			"{0}|plural(one=One item,other={0} items) didn't fit: a payment holds at most {1} items."),
			Skips.NoRoom, FText::AsNumber(AC_HOUSING_MAX_STAGED_ITEMS)));
	}
	return FText::Join(FText::FromString(TEXT(" ")), Parts);
}

void UAcHousingDomain::ClearStaging()
{
	if (PendingRequestId != 0u)
	{
		return;
	}
	StagedIids.Reset();
	SetContextStatus(FText::GetEmpty(), EAcUiTone::Normal);
	ContextChanged.Broadcast();
}

void UAcHousingDomain::PruneStaging()
{
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (!Inventory || !Inventory->IsValid() || PendingRequestId != 0u)
	{
		// A payment in flight shows what it sent until it settles.
		return;
	}
	const int32 Removed = StagedIids.RemoveAll([Inventory](int64 Iid)
	{
		FAcUiInventoryItem Item;
		return !Inventory->FindItem(Iid, Item) || Item.bWielded;
	});
	if (Removed > 0)
	{
		ContextChanged.Broadcast();
	}
}

bool UAcHousingDomain::CanSubmitStaged(bool bConfirmed, FString& OutReason) const
{
	return ValidateAction(GetContextAction(), StagedIids, bConfirmed, OutReason);
}

bool UAcHousingDomain::SubmitStaged(bool bConfirmed, FString& OutReason)
{
	return SubmitAction(GetContextAction(), StagedIids, bConfirmed, OutReason);
}

#undef LOCTEXT_NAMESPACE
