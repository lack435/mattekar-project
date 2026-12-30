#include "AcHousingDomain.h"
#include "AcBookCodePage.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeHarnessSection.h"
#include "AcBridgeReader.h"
#include "AcFrameContext.h"
#include "AcHousingContextWidget.h"
#include "AcHousingPaymentRules.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeHousing.h"
#include "AcNativeHousingState.h"
#include "AcSocialModel.h"
#include "AcUiInventoryModel.h"
#include "Engine/Engine.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#endif

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

#define LOCTEXT_NAMESPACE "MattekarHousing"

void UAcHousingDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
	Model = NewObject<UAcHousingModel>(this);
	Model->OnHousingChanged.AddUniqueDynamic(this, &UAcHousingDomain::HandleModelChanged);
	Model->SetUnavailable();
	EnsureContextWidget();
}

void UAcHousingDomain::Deinitialize()
{
	if (Model)
	{
		Model->SetUnavailable();
		Model->OnHousingChanged.RemoveDynamic(this, &UAcHousingDomain::HandleModelChanged);
	}
	TeardownContextWidget();
	Model = nullptr;
	Subsystem = nullptr;
	TestInventoryDomain = nullptr;
	TestSocialModel = nullptr;
	StagedIids.Reset();
	SubmittedItems.Reset();
	StagedBridgeEpoch = 0;
	StagedProfileGeneration = 0;
	DismissedBridgeEpoch = 0;
	DismissedProfileGeneration = 0;
	ContextStatus = FText::GetEmpty();
	ContextStatusTone = EAcUiTone::Normal;
	LastHousingSeq = 0;
	LastProfileSeq = 0;
	LastAccessSeq = 0;
	PendingRequestSeq = 0;
	PendingRequestId = 0;
	PendingAction = 0;
	RetryBlockedProfileGeneration = 0;
	PendingManagementRequestSeq = 0;
	PendingManagementRequestId = 0;
	PendingManagementAction = 0;
	PendingManagementName.Reset();
}

void UAcHousingDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (Subsystem == nullptr || Model == nullptr || Subsystem->GetReader() == nullptr)
	{
		return;
	}
	if (GetNativeLobby() && Model->BridgeEpoch && (!Ctx.bInWorld || Model->BridgeEpoch != Ctx.BridgeEpoch))
	{
		OnBridgeLost();
	}
	FAcHousingSnapshotState Snapshot;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadHousing(LastHousingSeq, Snapshot, &bRejected))
	{
		if (Snapshot.bValid && Snapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Snapshot.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySnapshot(Snapshot);
		}
		else
		{
			Model->SetUnavailable();
		}
	}
	else if (bRejected || (Model->bValid &&
		(!Ctx.bInWorld || Ctx.PlayerGuid == 0u || Model->PlayerIid != Ctx.PlayerGuid)))
	{
		Model->SetUnavailable();
	}

	FAcHousingProfileState Profile;
	bRejected = false;
	if (Subsystem->GetReader()->ReadHousingProfile(LastProfileSeq, Profile, &bRejected))
	{
		if (Profile.bValid && Profile.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Profile.PlayerIid == Ctx.PlayerGuid)
		{
			ApplyProfile(Profile);
		}
		else
		{
			Model->SetProfileUnavailable();
		}
	}
	else if (bRejected || (Model->bContextActive &&
		(!Ctx.bInWorld || Ctx.PlayerGuid == 0u || Model->PlayerIid != Ctx.PlayerGuid)))
	{
		Model->SetProfileUnavailable();
	}
	FAcHousingAccessState Access;
	bRejected = false;
	if (Subsystem->GetReader()->ReadHousingAccess(LastAccessSeq, Access, &bRejected))
	{
		if (Access.bValid && Access.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Access.PlayerIid == Ctx.PlayerGuid)
		{
			ApplyAccess(Access);
		}
		else
		{
			Model->SetAccessUnavailable();
		}
	}
	else if (bRejected || (Model->bAccessValid &&
		(!Ctx.bInWorld || Ctx.PlayerGuid == 0u || Model->PlayerIid != Ctx.PlayerGuid)))
	{
		Model->SetAccessUnavailable();
	}
	PollActionResult();
	PollManagementResult();
	EnsureContextWidget();
}

void UAcHousingDomain::OnBridgeLost()
{
	LastHousingSeq = 0;
	LastProfileSeq = 0;
	LastAccessSeq = 0;
	DismissedBridgeEpoch = 0;
	DismissedProfileGeneration = 0;
	ContextStatus = FText::GetEmpty();
	ContextStatusTone = EAcUiTone::Normal;
	if (Model)
	{
		const bool bResultWasPending = PendingRequestId != 0u;
		const uint32 LostAction = PendingAction;
		Model->SetUnavailable();
		if (bResultWasPending)
		{
			Model->SetOperationState(false, LostAction == AC_HOUSING_ACTION_BUY
				? LOCTEXT("PurchaseUnconfirmed", "The game didn't confirm the purchase. Use the marker again before trying again.").ToString()
				: LOCTEXT("PaymentUnconfirmed", "The game didn't confirm the payment. Use the marker again before trying again.").ToString());
		}
	}
	PendingRequestSeq = 0;
	PendingRequestId = 0;
	PendingAction = 0;
	SubmittedItems.Reset();
	PendingManagementRequestSeq = 0;
	PendingManagementRequestId = 0;
	PendingManagementAction = 0;
	PendingManagementName.Reset();
	RetryBlockedProfileGeneration = 0;
}

void UAcHousingDomain::ApplyProfile(const FAcHousingProfileState& Profile)
{
	bool bRetryBoundaryAdvanced = false;
	if (RetryBlockedProfileGeneration != 0u &&
		(RetryBlockedProfileGeneration == MAX_uint64 ||
		 Profile.Generation != RetryBlockedProfileGeneration))
	{
		RetryBlockedProfileGeneration = 0u;
		bRetryBoundaryAdvanced = true;
		if (PendingRequestId == 0u)
		{
			// The window's "use the marker again" line is answered.
			ContextStatus = FText::GetEmpty();
			ContextStatusTone = EAcUiTone::Normal;
		}
	}
	auto Convert = [](const TArray<FAcHousingPaymentState>& Source)
	{
		TArray<FAcHousingPaymentValue> Result;
		Result.Reserve(Source.Num());
		for (const FAcHousingPaymentState& Payment : Source)
		{
			FAcHousingPaymentValue Value;
			Value.Wcid = static_cast<int32>(Payment.Wcid);
			Value.Required = static_cast<int64>(Payment.Required);
			Value.Paid = static_cast<int64>(Payment.Paid);
			Value.SingularName = Payment.Singular;
			Value.PluralName = Payment.Plural;
			Result.Add(MoveTemp(Value));
		}
		return Result;
	};
	Model->ReplaceProfile(Profile.BridgeEpoch, Profile.PlayerEpoch, Profile.PlayerIid,
		Profile.Generation, Profile.bActive, Profile.MarkerIid, Profile.HouseId,
		Profile.OwnerIid, Profile.OwnerName, Profile.HouseType, Profile.MinLevel,
		Convert(Profile.Purchase), Convert(Profile.Maintenance));
	if (bRetryBoundaryAdvanced)
	{
		// The marker was used again: another payment may go (nothing to say).
		Model->SetOperationState(false, FString());
	}
}

bool UAcHousingDomain::ValidateAction(uint32 Action, const TArray<int64>& ItemIids,
	bool bConfirmed, FString& OutReason, TArray<int64>* OutNormalizedItemIids) const
{
	using namespace AcHousingPaymentRules;
	OutReason.Reset();
	if (OutNormalizedItemIids)
	{
		OutNormalizedItemIids->Reset();
	}
	if (!Model || !Model->bContextActive || Model->ProfileGeneration <= 0 || Model->MarkerIid == 0)
	{
		// No marker's window is shown: nothing to say.
		return false;
	}
	if (PendingRequestId != 0u)
	{
		OutReason = LOCTEXT("WaitForPayment", "Wait for the last payment to finish.").ToString();
		return false;
	}
	if (RetryBlockedProfileGeneration == static_cast<uint64>(Model->ProfileGeneration))
	{
		OutReason = LOCTEXT("UseMarkerAgain", "Use the marker again before trying again.").ToString();
		return false;
	}
	if (ItemIids.IsEmpty())
	{
		OutReason = LOCTEXT("AddSomething", "Add something to pay with.").ToString();
		return false;
	}
	if (ItemIids.Num() > GetMaxStagedItems())
	{
		OutReason = FText::Format(LOCTEXT("AddUpTo", "Add up to {0} items."),
			FText::AsNumber(AC_HOUSING_MAX_STAGED_ITEMS)).ToString();
		return false;
	}
	if (Action == AC_HOUSING_ACTION_BUY)
	{
		if (Model->ContextOwnerIid != 0)
		{
			OutReason = LOCTEXT("AlreadyOwned", "Someone already owns this house.").ToString();
			return false;
		}
		if (Model->ContextHouseType != 4 && !bConfirmed)
		{
			OutReason = LOCTEXT("ConfirmFirst", "Confirm the purchase first.").ToString();
			return false;
		}
	}
	else if (Action == AC_HOUSING_ACTION_MAINTENANCE)
	{
		if (Model->ContextOwnerIid == 0)
		{
			OutReason = LOCTEXT("NoOwner", "No one owns this house yet.").ToString();
			return false;
		}
		// Anyone may pay an owned house's maintenance, as retail allows (gmSlumlordUI_IsPaymentAllowed);
		// another player's house asks first (retail's proxy question).
		if (Model->ContextOwnerIid != static_cast<int64>(Model->PlayerIid) && !bConfirmed)
		{
			OutReason = LOCTEXT("ConfirmProxy", "Confirm paying for someone else's house first.").ToString();
			return false;
		}
	}
	else
	{
		OutReason = LOCTEXT("CantDoThat", "The game can't do that.").ToString();
		return false;
	}

	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (!Inventory || !Inventory->IsValid())
	{
		OutReason = LOCTEXT("PackNotArrived", "Your pack hasn't arrived yet.").ToString();
		return false;
	}
	TSet<int64> Seen;
	TArray<FTradeNoteContribution> TradeNotes;
	TMap<int64, int64> TradeNoteUnitByIid;
	const TArray<FAcHousingPaymentValue>& Requirements =
		Action == AC_HOUSING_ACTION_BUY
			? Model->ContextPurchaseRequirements : Model->ContextMaintenanceRequirements;
	for (const int64 Iid : ItemIids)
	{
		FAcUiInventoryItem Item;
		if (Iid <= 0 || Seen.Contains(Iid) || !Inventory->FindItem(Iid, Item) || Item.bWielded)
		{
			OutReason = LOCTEXT("PackOnly", "Only items in your pack can pay.").ToString();
			return false;
		}
		Seen.Add(Iid);
		FItemPayment Payment;
		if (!ClassifyItem(Item, Requirements, Payment))
		{
			OutReason = FText::Format(LOCTEXT("CantPay", "{0} can't pay for this house."),
				FText::FromString(Item.Name)).ToString();
			return false;
		}
		if (Payment.bTradeNote)
		{
			TradeNotes.Add({Iid, Payment.UnitValue, Payment.Quantity});
			TradeNoteUnitByIid.Add(Iid, Payment.UnitValue);
		}
	}
	TSet<int64> ContributingTradeNotes;
	for (const FAcHousingPaymentValue& Payment : Requirements)
	{
		if (Payment.Wcid == PyrealClass())
		{
			TArray<FTradeNoteContribution> Notes = TradeNotes;
			CreditTradeNotes(Notes, Payment.Remaining(), &ContributingTradeNotes);
			break;
		}
	}
	for (const FTradeNoteContribution& Note : TradeNotes)
	{
		if (!ContributingTradeNotes.Contains(Note.Iid))
		{
			OutReason = LOCTEXT("NoteTooLarge", "That Trade Note is worth more than is still owed.").ToString();
			return false;
		}
	}
	if (Action == AC_HOUSING_ACTION_BUY)
	{
		const TMap<int32, int64> Owed = ComputeOwed(Requirements, *Inventory, ItemIids);
		for (const TPair<int32, int64>& Row : Owed)
		{
			if (Row.Value > 0)
			{
				OutReason = LOCTEXT("PayInFull", "Add enough to pay every requirement in full.").ToString();
				return false;
			}
		}
	}
	if (OutNormalizedItemIids)
	{
		*OutNormalizedItemIids = ItemIids;
		OutNormalizedItemIids->Sort([&TradeNoteUnitByIid](int64 A, int64 B)
		{
			const int64* AUnit = TradeNoteUnitByIid.Find(A);
			const int64* BUnit = TradeNoteUnitByIid.Find(B);
			if ((AUnit != nullptr) != (BUnit != nullptr))
			{
				return AUnit != nullptr;
			}
			if (AUnit && *AUnit != *BUnit)
			{
				return *AUnit > *BUnit;
			}
			return A < B;
		});
	}
	return true;
}

bool UAcHousingDomain::CanSubmitAction(uint32 Action,
	const TArray<int64>& ItemIids, bool bConfirmed, FString& OutReason) const
{
	return ValidateAction(Action, ItemIids, bConfirmed, OutReason);
}

bool UAcHousingDomain::SubmitAction(uint32 Action, const TArray<int64>& ItemIids,
	bool bConfirmed, FString& OutReason)
{
	TArray<int64> NormalizedItemIids;
	if (!ValidateAction(Action, ItemIids, bConfirmed, OutReason,
		&NormalizedItemIids)) return false;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FAcNativeHousingPayment Payment;
		Payment.RequestId = MakeActionRequestId();
		Payment.ProfileGeneration = static_cast<uint64>(Model->ProfileGeneration);
		Payment.PlayerId = Model->PlayerIid;
		Payment.MarkerId = static_cast<uint32>(Model->MarkerIid);
		Payment.Action = Action;
		Payment.bConfirmed = bConfirmed;
		for (const int64 Iid : NormalizedItemIids)
		{
			Payment.Items.Add(static_cast<uint32>(Iid));
		}
		if (!AcLobbyNativeHousing::RequestPayment(*Lobby, Model->BridgeEpoch, Payment))
		{
			OutReason = LOCTEXT("GameBusy", "The game is busy. Try again.").ToString();
			return false;
		}
		BeginAction(Action, 0, Payment.RequestId, NormalizedItemIids);
		return true;
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	// A writer with no section open (no client, or a gallery on a Harness section) cannot send:
	// say so here rather than blaming a busy game when the submit below refuses.
	if (Writer == nullptr || !Writer->IsConnected())
	{
		OutReason = LOCTEXT("NotConnected", "The game isn't connected.").ToString();
		return false;
	}
	FAcHousingActionRequest Request;
	Request.RequestId = MakeActionRequestId();
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.PlayerEpoch = Model->PlayerEpoch;
	Request.PlayerIid = Model->PlayerIid;
	Request.ExpectedProfileGeneration = static_cast<uint64>(Model->ProfileGeneration);
	Request.Action = Action;
	Request.MarkerIid = static_cast<uint32>(Model->MarkerIid);
	Request.bConfirmed = bConfirmed;
	for (const int64 Iid : NormalizedItemIids)
		Request.ItemIids.Add(static_cast<uint32>(Iid));
	uint32 RequestSeq = 0;
	if (!Writer->SubmitHousingAction(Request, RequestSeq))
	{
		OutReason = LOCTEXT("GameBusy", "The game is busy. Try again.").ToString();
		return false;
	}
	BeginAction(Action, RequestSeq, Request.RequestId, NormalizedItemIids);
	return true;
}

uint64 UAcHousingDomain::MakeActionRequestId()
{
	const uint64 RequestId = (static_cast<uint64>(Model ? Model->PlayerEpoch : 0u) << 32) |
		static_cast<uint64>(NextRequestCounter++);
	return RequestId != 0u ? RequestId : 1u;
}

void UAcHousingDomain::BeginAction(uint32 Action, uint32 RequestSeq, uint64 RequestId, const TArray<int64>& ItemIids)
{
	PendingRequestSeq = RequestSeq;
	PendingRequestId = RequestId;
	PendingAction = Action;
	// What was sent, as it was: the window shows it pending until the result, even once the game
	// has taken the items from the pack.
	SubmittedItems.Reset();
	if (const UAcUiInventoryModel* Inventory = GetInventoryModel())
	{
		for (const int64 Iid : ItemIids)
		{
			FAcUiInventoryItem Item;
			if (Inventory->FindItem(Iid, Item))
			{
				SubmittedItems.Add(MoveTemp(Item));
			}
		}
	}
	const FText Progress = Action == AC_HOUSING_ACTION_BUY
		? LOCTEXT("Buying", "Buying...") : LOCTEXT("Paying", "Paying...");
	// The window's footer, and the Property tab's line (the model's), both say it.
	ContextStatus = Progress;
	ContextStatusTone = EAcUiTone::Normal;
	if (Model)
	{
		Model->SetOperationState(true, Progress.ToString());
	}
}

bool UAcHousingDomain::BeginFixtureAction(FString& OutReason)
{
	OutReason.Reset();
	if (AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		OutReason = TEXT("a fixture payment needs a Harness section (AC_BRIDGE_TEST_SECTION)");
		return false;
	}
	TArray<int64> NormalizedItemIids;
	const uint32 Action = GetContextAction();
	if (!ValidateAction(Action, StagedIids, true, OutReason, &NormalizedItemIids))
	{
		if (OutReason.IsEmpty())
		{
			OutReason = TEXT("no marker's window is shown");
		}
		return false;
	}
	// Never sent: the writer opens nothing on a Harness section, so the payment stays in flight until
	// SettleFixtureAction answers it.
	BeginAction(Action, 0u, MakeActionRequestId(), NormalizedItemIids);
	return true;
}

bool UAcHousingDomain::SettleFixtureAction(uint32 State, FString& OutReason)
{
	OutReason.Reset();
	if (AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		OutReason = TEXT("a fixture result needs a Harness section (AC_BRIDGE_TEST_SECTION)");
		return false;
	}
	if (PendingRequestId == 0u || Model == nullptr)
	{
		OutReason = TEXT("no payment is in flight");
		return false;
	}
	SettleActionResult(State, 0u);
	return true;
}

bool UAcHousingDomain::CanSubmitManagement(uint32 Action, bool bValue,
	const FString& Name, FString& OutReason) const
{
	OutReason.Reset();
	if (Model == nullptr || !Model->bValid ||
		!Model->bComplete || Model->Generation <= 0)
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	if (PendingRequestId != 0u || PendingManagementRequestId != 0u)
	{
		OutReason = TEXT("Wait for the last property change to finish.");
		return false;
	}
	if (Action != AC_HOUSING_ACTION_RECALL_MANSION && !Model->bHasHouse)
	{
		OutReason = TEXT("You don't own a property.");
		return false;
	}
	// A boot needs only the house: anyone on the property can be booted, guest or not. So does the recall, and Classic
	// GDL never sends the access list.
	const bool bBoot = IsBootAction(Action);
	const bool bAccessBound = Action != AC_HOUSING_ACTION_RECALL_MANSION &&
		Action != AC_HOUSING_ACTION_RECALL_HOUSE &&
		Action != AC_HOUSING_ACTION_ABANDON &&
		Action != AC_HOUSING_ACTION_SET_HOOKS_VISIBLE && !bBoot;
	if (bAccessBound &&
		(!Model->bAccessValid || Model->AccessGeneration <= 0))
	{
		OutReason = TEXT("Access settings haven't arrived yet.");
		return false;
	}
	const bool bNamed = Action == AC_HOUSING_ACTION_ADD_GUEST ||
		Action == AC_HOUSING_ACTION_REMOVE_GUEST ||
		Action == AC_HOUSING_ACTION_SET_GUEST_STORAGE ||
		Action == AC_HOUSING_ACTION_BOOT_PLAYER;
	if (Action < AC_HOUSING_ACTION_SET_OPEN ||
		Action > AC_HOUSING_ACTION_BOOT_ALL)
	{
		OutReason = TEXT("The game can't do that.");
		return false;
	}
	const FString Trimmed = Name.TrimStartAndEnd();
	FTCHARToUTF8 Utf8(*Trimmed);
	const int32 NameLength = UsesNativeManagement() ? Trimmed.Len() : Utf8.Length();
	if (bNamed && (NameLength <= 0 || NameLength >= static_cast<int32>(AC_HOUSING_GUEST_NAME_MAX)))
	{
		OutReason = TEXT("Enter a player's name.");
		return false;
	}
	if (!bNamed && !Trimmed.IsEmpty())
	{
		OutReason = TEXT("Clear the name first.");
		return false;
	}
	// ACE refuses both allegiance settings, grant and revoke, to a player in no allegiance
	// (WeenieError YouAreNotInAllegiance). While the allegiance is unknown the button stays on:
	// the bridge ends a refused change as soon as the game answers.
	if ((Action == AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST ||
		 Action == AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE) && IsKnownOutsideAllegiance())
	{
		OutReason = TEXT("You aren't in an allegiance.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_SET_HOOKS_VISIBLE)
	{
		// A server that removes hidden hooks leaves nothing to know them by, so the native client may still ask.
		if (Model->HookGeneration <= 0 ||
			(Model->HookVisibility == AC_HOUSING_HOOK_VISIBILITY_UNKNOWN && !UsesNativeManagement()))
		{
			OutReason = TEXT("Hook settings haven't arrived yet.");
			return false;
		}
		if ((bValue && Model->HookVisibility == AC_HOUSING_HOOK_VISIBILITY_VISIBLE) ||
			(!bValue && Model->HookVisibility == AC_HOUSING_HOOK_VISIBILITY_HIDDEN))
		{
			OutReason = bValue ? TEXT("Empty hooks are already shown.")
				: TEXT("Empty hooks are already hidden.");
			return false;
		}
	}
	const FAcHousingGuestValue* Guest = Model->Guests.FindByPredicate(
		[&Trimmed](const FAcHousingGuestValue& Value)
		{
			return Value.Name.Equals(Trimmed, ESearchCase::IgnoreCase);
		});
	if (Action == AC_HOUSING_ACTION_ADD_GUEST && Guest != nullptr)
	{
		OutReason = TEXT("That player is already a guest.");
		return false;
	}
	if ((Action == AC_HOUSING_ACTION_REMOVE_GUEST ||
		 Action == AC_HOUSING_ACTION_SET_GUEST_STORAGE) && Guest == nullptr)
	{
		OutReason = TEXT("That player isn't a guest.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_SET_GUEST_STORAGE &&
		Guest != nullptr && Guest->bStorage == bValue)
	{
		OutReason = bValue ? TEXT("That player can already use your storage.")
			: TEXT("That player can't use your storage.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_SET_OPEN && Model->bOpenHouse == bValue)
	{
		OutReason = bValue ? TEXT("Your property is already open to the public.")
			: TEXT("Your property is already closed to the public.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST &&
		Model->bAllegianceGuest == bValue)
	{
		OutReason = bValue ? TEXT("Your allegiance can already visit.")
			: TEXT("Your allegiance can't visit.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE &&
		Model->bAllegianceStorage == bValue)
	{
		OutReason = bValue ? TEXT("Your allegiance can already use your storage.")
			: TEXT("Your allegiance can't use your storage.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_REMOVE_ALL_GUESTS && Model->Guests.IsEmpty())
	{
		OutReason = TEXT("You have no guests.");
		return false;
	}
	if (Action == AC_HOUSING_ACTION_REMOVE_ALL_STORAGE &&
		!Model->Guests.ContainsByPredicate([](const FAcHousingGuestValue& Guest)
		{
			return Guest.bStorage;
		}))
	{
		OutReason = TEXT("No guest can use your storage.");
		return false;
	}
	return true;
}

static AcCore::EHousingActionType NativeHousingManagementAction(uint32 Action)
{
	using AcCore::EHousingActionType;
	switch (Action)
	{
	case AC_HOUSING_ACTION_SET_OPEN:
		return EHousingActionType::SetOpenHouseStatus;
	case AC_HOUSING_ACTION_ADD_GUEST:
		return EHousingActionType::AddGuest;
	case AC_HOUSING_ACTION_REMOVE_GUEST:
		return EHousingActionType::RemoveGuest;
	case AC_HOUSING_ACTION_SET_GUEST_STORAGE:
		return EHousingActionType::SetGuestStorage;
	case AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST:
		return EHousingActionType::SetAllegianceGuest;
	case AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE:
		return EHousingActionType::SetAllegianceStorage;
	case AC_HOUSING_ACTION_RECALL_HOUSE:
		return EHousingActionType::RecallHouse;
	case AC_HOUSING_ACTION_RECALL_MANSION:
		return EHousingActionType::RecallMansion;
	case AC_HOUSING_ACTION_REMOVE_ALL_GUESTS:
		return EHousingActionType::RemoveAllGuests;
	case AC_HOUSING_ACTION_REMOVE_ALL_STORAGE:
		return EHousingActionType::RemoveAllStorage;
	case AC_HOUSING_ACTION_ABANDON:
		return EHousingActionType::AbandonHouse;
	case AC_HOUSING_ACTION_SET_HOOKS_VISIBLE:
		return EHousingActionType::SetHooksVisible;
	case AC_HOUSING_ACTION_BOOT_PLAYER:
		return EHousingActionType::BootGuest;
	case AC_HOUSING_ACTION_BOOT_ALL:
		return EHousingActionType::BootAll;
	default:
		return {};
	}
}

bool UAcHousingDomain::SubmitManagement(uint32 Action, bool bValue,
	const FString& Name, FString& OutReason)
{
	if (!CanSubmitManagement(Action, bValue, Name, OutReason))
	{
		if (Model != nullptr) Model->SetOperationState(false, OutReason);
		return false;
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	UAcLobbyDomain* Lobby = GetNativeLobby();
	if (!Lobby && (!Writer || !Writer->IsConnected()))
	{
		OutReason = TEXT("The game isn't connected.");
		Model->SetOperationState(false, OutReason);
		return false;
	}
	FAcHousingManagementRequest Request;
	Request.RequestId = MakeActionRequestId();
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.PlayerEpoch = Model->PlayerEpoch;
	Request.PlayerIid = Model->PlayerIid;
	Request.ExpectedAccessGeneration = Model->AccessGeneration > 0
		? static_cast<uint64>(Model->AccessGeneration) : 0u;
	Request.ExpectedHouseGeneration = static_cast<uint64>(Model->Generation);
	Request.ExpectedHookGeneration = Model->HookGeneration > 0
		? static_cast<uint64>(Model->HookGeneration) : 0u;
	Request.Action = Action;
	Request.Value = bValue ? 1u : 0u;
	Request.Name = Name.TrimStartAndEnd();
	uint32 RequestSeq = 0u;
	bool bSubmitted = false;
	if (Lobby)
	{
		char EncodedName[AC_HOUSING_GUEST_NAME_MAX]{};
		int32 EncodedLength = 0;
		if (!AcBookCodePage::Encode(Request.Name, EncodedName, UE_ARRAY_COUNT(EncodedName), EncodedLength))
		{
			OutReason = LOCTEXT("HousingNameEncoding", "Use letters the game supports.").ToString();
			Model->SetOperationState(false, OutReason);
			return false;
		}
		bSubmitted = AcLobbyNativeHousing::RequestManagement(*Lobby, Request.PlayerEpoch, {
			Request.RequestId, Request.ExpectedHouseGeneration, Request.ExpectedAccessGeneration,
			Request.ExpectedHookGeneration, Request.PlayerIid, NativeHousingManagementAction(Action),
			bValue, std::string(EncodedName, EncodedLength)});
	}
	else
	{
		bSubmitted = Writer->SubmitHousingManagement(Request, RequestSeq);
	}
	if (!bSubmitted)
	{
		OutReason = TEXT("The game is busy. Try again.");
		Model->SetOperationState(false, OutReason);
		return false;
	}
	PendingManagementRequestSeq = RequestSeq;
	PendingManagementRequestId = Request.RequestId;
	PendingManagementAction = Action;
	PendingManagementName = Request.Name;
	if (Action == AC_HOUSING_ACTION_RECALL_HOUSE ||
		Action == AC_HOUSING_ACTION_RECALL_MANSION)
	{
		Model->SetOperationState(true, TEXT("Recalling..."));
	}
	else if (Action == AC_HOUSING_ACTION_ABANDON)
	{
		Model->SetOperationState(true, TEXT("Abandoning your property..."));
	}
	else if (Action == AC_HOUSING_ACTION_SET_HOOKS_VISIBLE)
	{
		Model->SetOperationState(true, TEXT("Changing your hooks..."));
	}
	else if (IsBootAction(Action))
	{
		Model->SetOperationState(true, TEXT("Booting..."));
	}
	else
	{
		Model->SetOperationState(true, TEXT("Changing access..."));
	}
	return true;
}

bool UAcHousingDomain::UsesNativeManagement() const
{
	return GetNativeLobby() != nullptr;
}

int32 UAcHousingDomain::GetMaxStagedItems() const
{
	return GetNativeLobby() ? MAX_int32 : static_cast<int32>(AC_HOUSING_MAX_STAGED_ITEMS);
}

UAcLobbyDomain* UAcHousingDomain::GetNativeLobby() const
{
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	return Lobby && Lobby->IsNativeBackend() ? Lobby : nullptr;
}

void UAcHousingDomain::PollActionResult()
{
	if (Subsystem == nullptr || Model == nullptr) return;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FAcNativeHousingResult Result;
		if (PendingRequestId && AcLobbyNativeHousing::TakeResult(*Lobby, PendingRequestId, Result))
		{
			SettleActionResult(Result.State, Result.Error);
		}
		return;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	if (Writer == nullptr) return;
	if (PendingRequestId == 0u)
	{
		bool bSettled = false;
		if (Writer->AcknowledgeOrphanedHousingActionResult(bSettled))
		{
			// An earlier session's result: another payment waits for the marker to be used again.
			Model->SetOperationState(false, FString());
			RetryBlockedProfileGeneration = Model->ProfileGeneration > 0
				? static_cast<uint64>(Model->ProfileGeneration) : MAX_uint64;
		}
		return;
	}
	FAcHousingActionResultState Result;
	if (!Writer->ReadHousingActionResult(PendingRequestSeq, PendingRequestId, Result)) return;
	if (Writer->AcknowledgeHousingActionResult(Result.PublishedSeq,
		PendingRequestSeq, PendingRequestId, Result.State))
	{
		SettleActionResult(Result.State, Result.ErrorCode);
	}
}

void UAcHousingDomain::SettleActionResult(uint32 State, uint32 ErrorCode)
{
	if (Model == nullptr)
	{
		return;
	}
	// Success says nothing (the game's own line reaches Chat and Notifications); the rest is the
	// window's, while it is shown, and the Property tab's.
	const bool bBuy = PendingAction == AC_HOUSING_ACTION_BUY;
	FText Message;
	if (State == AC_HOUSING_ACTION_STATE_INDETERMINATE)
	{
		Message = bBuy
			? LOCTEXT("PurchaseUnconfirmed", "The game didn't confirm the purchase. Use the marker again before trying again.")
			: LOCTEXT("PaymentUnconfirmed", "The game didn't confirm the payment. Use the marker again before trying again.");
		RetryBlockedProfileGeneration = static_cast<uint64>(Model->ProfileGeneration);
	}
	else if (State != AC_HOUSING_ACTION_STATE_SUCCEEDED)
	{
		Message = bBuy ? LOCTEXT("PurchaseFailed", "The purchase didn't go through.")
			: LOCTEXT("PaymentFailed", "The payment didn't go through.");
		UE_LOG(LogAcCharacter, Log, TEXT("Housing action %u failed with client error %u."),
			PendingAction, ErrorCode);
	}
	PendingRequestSeq = 0;
	PendingRequestId = 0;
	PendingAction = 0;
	SubmittedItems.Reset();
	// Retail empties its payment lists once a payment is sent (gmSlumlordUI_MakePayment's
	// CleanItemLists); ours show the payment in flight, then empty when it settles.
	StagedIids.Reset();
	ContextStatus = IsContextPresented() ? Message : FText::GetEmpty();
	ContextStatusTone = Message.IsEmpty() ? EAcUiTone::Normal : EAcUiTone::Warning;
	// The model's change tells the window (HandleModelChanged); an unchanged one is told here.
	const FString Operation = Message.ToString();
	if (Model->IsOperationPending() || Model->GetOperationMessage() != Operation)
	{
		Model->SetOperationState(false, Operation);
	}
	else
	{
		ContextChanged.Broadcast();
	}
}

void UAcHousingDomain::PollManagementResult()
{
	if (Subsystem == nullptr || Model == nullptr) return;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FAcNativeHousingResult Result;
		if (PendingManagementRequestId && AcLobbyNativeHousing::TakeResult(*Lobby, PendingManagementRequestId, Result))
		{
			CompleteManagement(Result.State, Result.Error);
		}
		return;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	if (Writer == nullptr) return;
	if (PendingManagementRequestId == 0u)
	{
		bool bSettled = false;
		if (Writer->AcknowledgeOrphanedHousingManagementResult(bSettled))
		{
			Model->SetOperationState(false, FString());
		}
		return;
	}
	FAcHousingManagementResultState Result;
	if (!Writer->ReadHousingManagementResult(PendingManagementRequestSeq,
		PendingManagementRequestId, Result)) return;
	if (Writer->AcknowledgeHousingManagementResult(Result.PublishedSeq,
		PendingManagementRequestSeq, PendingManagementRequestId, Result.State))
	{
		CompleteManagement(Result.State, Result.ErrorCode);
	}
}

void UAcHousingDomain::CompleteManagement(uint32 State, uint32 ErrorCode)
{
	FString Message;
	// Success says nothing: the Property tab shows the change. A boot changes nothing the tab
	// shows and the game answers only in chat, so its success says it was asked and where to look.
	if (State == AC_HOUSING_ACTION_STATE_SUCCEEDED && IsBootAction(PendingManagementAction))
	{
		Message = BootRequestedMessage(PendingManagementAction, PendingManagementName);
	}
	else if (State == AC_HOUSING_ACTION_STATE_INDETERMINATE)
	{
		Message = TEXT("The game didn't confirm the change.");
	}
	else if (State != AC_HOUSING_ACTION_STATE_SUCCEEDED && State != AC_HOUSING_ACTION_STATE_NONE)
	{
		Message = ManagementFailureMessage(PendingManagementAction, ErrorCode, PendingManagementName);
		UE_LOG(LogAcCharacter, Log, TEXT("Housing management action %u failed with client error %u."),
			PendingManagementAction, ErrorCode);
	}
	PendingManagementRequestSeq = 0u;
	PendingManagementRequestId = 0u;
	PendingManagementAction = 0u;
	PendingManagementName.Reset();
	if (Model != nullptr)
	{
		Model->SetOperationState(false, Message);
	}
}

FString UAcHousingDomain::ManagementFailureMessage(uint32 Action, uint32 ErrorCode, const FString& Name)
{
	// NATIVE_FAILED is the game's refusal: the post-action guest list came back without the change
	// (ACE says why only in chat, "Nosuchname not found", or a WeenieError). Anything else failed
	// before the game was asked.
	if (IsBootAction(Action) && (ErrorCode == AC_HOUSING_ACTION_ERROR_NATIVE_REJECTED ||
		ErrorCode == AC_HOUSING_ACTION_ERROR_NATIVE_EXCEPTION))
	{
		// The client would not send the boot (a boot finishes on that acceptance; the
		// server's own refusals come back as chat lines).
		return Action == AC_HOUSING_ACTION_BOOT_PLAYER
			? FString::Printf(TEXT("The game couldn't ask to boot %s. Try again."), *Name)
			: FString(TEXT("The game couldn't ask to boot everyone. Try again."));
	}
	if (ErrorCode != AC_HOUSING_ACTION_ERROR_NATIVE_FAILED)
	{
		return TEXT("The game refused that.");
	}
	switch (Action)
	{
	case AC_HOUSING_ACTION_ADD_GUEST:
		return FString::Printf(TEXT("The game didn't add %s. Check the name; the chat says why."), *Name);
	case AC_HOUSING_ACTION_REMOVE_GUEST:
		return FString::Printf(TEXT("The game didn't remove %s; the chat says why."), *Name);
	case AC_HOUSING_ACTION_SET_GUEST_STORAGE:
		return FString::Printf(TEXT("The game didn't change %s's storage access; the chat says why."), *Name);
	case AC_HOUSING_ACTION_SET_ALLEGIANCE_GUEST:
	case AC_HOUSING_ACTION_SET_ALLEGIANCE_STORAGE:
		return TEXT("The game didn't change allegiance access; the chat says why.");
	case AC_HOUSING_ACTION_SET_OPEN:
		return TEXT("The game didn't change public access; the chat says why.");
	case AC_HOUSING_ACTION_REMOVE_ALL_GUESTS:
		return TEXT("The game didn't remove your guests; the chat says why.");
	case AC_HOUSING_ACTION_REMOVE_ALL_STORAGE:
		return TEXT("The game didn't revoke storage access; the chat says why.");
	default:
		return TEXT("The game refused that; the chat says why.");
	}
}

bool UAcHousingDomain::IsBootAction(uint32 Action)
{
	return Action == AC_HOUSING_ACTION_BOOT_PLAYER || Action == AC_HOUSING_ACTION_BOOT_ALL;
}

FString UAcHousingDomain::BootRequestedMessage(uint32 Action, const FString& Name)
{
	return Action == AC_HOUSING_ACTION_BOOT_PLAYER
		? FString::Printf(TEXT("Asked to boot %s."), *Name)
		: FString(TEXT("Asked to boot everyone."));
}

UAcSocialModel* UAcHousingDomain::GetSocialModel() const
{
	if (TestSocialModel != nullptr)
	{
		return TestSocialModel;
	}
	return Subsystem != nullptr ? Subsystem->GetSocialModel() : nullptr;
}

bool UAcHousingDomain::IsKnownOutsideAllegiance() const
{
	const UAcSocialModel* Social = GetSocialModel();
	return Social != nullptr && Social->IsAllegianceValid() && !Social->IsInAllegiance();
}

void UAcHousingDomain::EnsureContextWidget()
{
	if (ContextWidget != nullptr) return;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr) return;
	ContextWidget = CreateWidget<UAcHousingContextWidget>(World,
		UAcHousingContextWidget::StaticClass());
	if (ContextWidget != nullptr)
	{
		ContextWidget->SetHousingDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, ContextWidget);
	}
}

void UAcHousingDomain::TeardownContextWidget()
{
	if (ContextWidget == nullptr) return;
	ContextWidget->RemoveFromParent();
	ContextWidget->SetHousingDomain(nullptr);
	ContextWidget = nullptr;
}

void UAcHousingDomain::ApplySnapshot(const FAcHousingSnapshotState& Snapshot)
{
	auto Convert = [](const TArray<FAcHousingPaymentState>& Source)
	{
		TArray<FAcHousingPaymentValue> Result;
		Result.Reserve(Source.Num());
		for (const FAcHousingPaymentState& Payment : Source)
		{
			FAcHousingPaymentValue Value;
			Value.Wcid = static_cast<int32>(Payment.Wcid);
			Value.Required = static_cast<int64>(Payment.Required);
			Value.Paid = static_cast<int64>(Payment.Paid);
			Value.SingularName = Payment.Singular;
			Value.PluralName = Payment.Plural;
			Result.Add(MoveTemp(Value));
		}
		return Result;
	};
	Model->ReplaceSnapshot(Snapshot.BridgeEpoch, Snapshot.PlayerEpoch,
		Snapshot.PlayerIid, Snapshot.Generation, Snapshot.bHasHouse,
		Snapshot.PurchaseTime, Snapshot.MaintenanceTime, Snapshot.HouseType,
		Snapshot.MaintenanceFree, Snapshot.CellId,
		FVector(Snapshot.Origin), Snapshot.HookVisibility,
		Snapshot.HookGeneration, Convert(Snapshot.Purchase),
		Convert(Snapshot.Maintenance));
}

void UAcHousingDomain::ApplyAccess(const FAcHousingAccessState& Access)
{
	TArray<FAcHousingGuestValue> Guests;
	Guests.Reserve(Access.Guests.Num());
	for (const FAcHousingGuestState& Guest : Access.Guests)
	{
		FAcHousingGuestValue Value;
		Value.Iid = static_cast<int64>(Guest.Iid);
		Value.Name = Guest.Name;
		Value.bStorage = Guest.bStorage;
		Guests.Add(MoveTemp(Value));
	}
	Model->ReplaceAccess(Access.BridgeEpoch, Access.PlayerEpoch,
		Access.PlayerIid, Access.Generation, Access.bOpenHouse,
		Access.bAllegianceGuest, Access.bAllegianceStorage,
		MoveTemp(Guests));
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHousingTradeNoteCoverageTest,
	"Mattekar.Housing.TradeNoteCoverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHousingTradeNoteCoverageTest::RunTest(const FString&)
{
	using namespace AcHousingPaymentRules;
	TestEqual(TEXT("a stack-total value is reduced to the note denomination"),
		TradeNoteUnitValue(1000000, 4), int64(250000));
	TestEqual(TEXT("an indivisible stack value is rejected"),
		TradeNoteUnitValue(1000001, 4), int64(0));

	TArray<FTradeNoteContribution> Notes;
	Notes.Add({2, 250000, 1});
	Notes.Add({1, 250000, 4});
	TestEqual(TEXT("stacked notes contribute their real total, not total times quantity"),
		CreditTradeNotes(Notes, 2000000), int64(1250000));
	TestTrue(TEXT("notes-first credit plus loose Pyreals covers independent of IID order"),
		CreditTradeNotes(Notes, 2000000) + 800000 >= 2000000);

	TArray<FTradeNoteContribution> Overlarge;
	Overlarge.Add({3, 250000, 1});
	TestEqual(TEXT("a denomination larger than the requirement cannot make change"),
		CreditTradeNotes(Overlarge, 200000), int64(0));
	return true;
}
#endif

#undef LOCTEXT_NAMESPACE
