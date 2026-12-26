#include "AcCraftingDomain.h"

#include "AcBridgeReader.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeCrafting.h"
#include "AcNativeCraftingState.h"
#include "AcNativeSessionTypes.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeHarnessSection.h"
#include "AcCraftingReconciliation.h"
#include "AcCraftingStaging.h"
#include "AcCraftingWidget.h"
#include "AcFrameContext.h"
#include "AcInventoryDomain.h"
#include "AcItemTooltipText.h"
#include "AcSettingsModel.h"
#include "AcShellGamepad.h"
#include "AcUiModel.h"
#include "Engine/World.h"
#include "ac_bridge_protocol.h" // AC_INVENTORY_META_MATERIAL_WORKMANSHIP
#include "Engine/Engine.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"

#define LOCTEXT_NAMESPACE "MattekarCrafting"

static constexpr double GAcSalvageReconciliationTimeoutSeconds = 5.0;
static const FName GAcSalvageMultipleSettingId(TEXT("gameplay.salvage_multiple"));

/** "12 Steel": a result row's units and its material, as the game names it. */
static FText SalvageRowText(uint32 Units, uint32 Material)
{
	const FText Name = AcItemTooltipText::MaterialName(static_cast<int32>(Material));
	return Name.IsEmpty()
		? FText::Format(LOCTEXT("SalvageRowUnnamed", "{0}|plural(one=unit,other={0} units) of salvage"), Units)
		: FText::Format(LOCTEXT("SalvageRow", "{0} {1}"), FText::AsNumber(Units), Name);
}

static FText JoinTexts(const TArray<FText>& Parts)
{
	FText Joined;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		Joined = Index == 0 ? Parts[Index]
			: FText::Format(LOCTEXT("JoinComma", "{0}, {1}"), Joined, Parts[Index]);
	}
	return Joined;
}

static FString OneMaterialRefusal()
{
	return LOCTEXT("OneMaterial", "Only one material type can be salvaged at a time.").ToString();
}

static FString BatchLimitRefusal()
{
	return FText::Format(LOCTEXT("BatchLimit", "A salvage holds at most {0} items."),
		FText::AsNumber(AC_CRAFTING_MAX_ITEMS)).ToString();
}

/** The transport is recovering: items may be staged, Salvage waits. */
static FString SalvagePausedText()
{
	return LOCTEXT("SalvagePaused", "Salvage is paused while the game reconnects. You can still add items.").ToString();
}

/** An Ust used again while items were staged: a new salvage starts with an empty list, as retail's does. */
static FString NewSalvageEmptiedText()
{
	return LOCTEXT("NewSalvageEmptied", "Using an Ust again emptied the list.").ToString();
}

/** The game didn't say how the salvage ended: the player checks the pack. */
static FString UnconfirmedSalvageText()
{
	return LOCTEXT("SalvageUnconfirmed",
		"The game didn't confirm the salvage. Check your pack before trying again.").ToString();
}

void UAcCraftingDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
	}
	Model = NewObject<UAcCraftingModel>(this);
	Model->SetUnavailable();
	EnsureWidget();
}

void UAcCraftingDomain::Deinitialize()
{
	if (Model) Model->SetUnavailable();
	TeardownWidget();
	Model = nullptr;
	Subsystem = nullptr;
	StagedIids.Reset();
	LastSessionSeq = 0;
	PresentedSessionGeneration = 0;
	DismissedSessionGeneration = 0;
	LastInventoryGeneration = 0;
	LastInventoryLocalRevision = 0;
	LastResultSeq = 0;
	ClearReconciliation();
	ClearOperationTracking();
}

UAcInventoryDomain* UAcCraftingDomain::GetInventoryDomain() const
{
	if (TestInventoryDomain != nullptr)
	{
		return TestInventoryDomain;
	}
	return Subsystem != nullptr ? Subsystem->GetInventoryDomain() : nullptr;
}

UAcUiInventoryModel* UAcCraftingDomain::GetInventoryModel() const
{
	if (TestInventoryDomain != nullptr)
	{
		return TestInventoryDomain->GetModel();
	}
	return Subsystem != nullptr ? Subsystem->GetInventoryModel() : nullptr;
}

bool UAcCraftingDomain::ReadSalvageMultiple(bool& bOutSnapshotAvailable) const
{
	if (const UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		bOutSnapshotAvailable = true;
		return AcLobbyNativeCrafting::CopySalvagePanel(*Lobby).bSalvageMultiple;
	}
	// The player's committed gameplay options, as the Inventory (and Settings) read them.
	bOutSnapshotAvailable = false;
	const UAcInventoryDomain* Inventory = GetInventoryDomain();
	const UAcSettingsModel* SettingsModel = Inventory != nullptr ? Inventory->GetSettingsModel() : nullptr;
	bool bEnabled = false;
	if (SettingsModel != nullptr && SettingsModel->IsGameplayAvailable() &&
		SettingsModel->GetGameplayCommittedValue(GAcSalvageMultipleSettingId, bEnabled))
	{
		bOutSnapshotAvailable = true;
		return bEnabled;
	}
	return false;
}

void UAcCraftingDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	if (Subsystem == nullptr || Model == nullptr || Subsystem->GetReader() == nullptr) return;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		TickNative(*Lobby, Ctx);
		return;
	}
	FAcCraftingSessionState Session;
	bool bRejected = false;
	if (Subsystem->GetReader()->ReadCraftingSession(LastSessionSeq, Session, &bRejected))
	{
		if (Session.bValid && Session.bHooksInstalled &&
			(Session.bMutationReady || Session.bStagingOnly) &&
			Ctx.bInWorld && Ctx.PlayerGuid != 0u && Session.PlayerIid == Ctx.PlayerGuid)
		{
			ApplySession(Session);
		}
		else
		{
			StagedIids.Reset();
			ClearReconciliation();
			ClearOperationTracking();
			Model->SetUnavailable();
		}
	}
	else if (bRejected || (Model->IsValid() &&
		(!Ctx.bInWorld || Ctx.PlayerGuid == 0u ||
		 Model->GetPlayerIid() != static_cast<int64>(Ctx.PlayerGuid))))
	{
		StagedIids.Reset();
		ClearReconciliation();
		ClearOperationTracking();
		Model->SetUnavailable();
	}

	UAcUiInventoryModel* Inventory = GetInventoryModel();
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	if (Writer != nullptr)
	{
		FAcCraftingOperationResultState Result;
		if (Writer->ReadCraftingOperationResult(LastResultSeq, Result))
		{
			ApplyOperationResult(Result);
		}
	}
	if (Inventory != nullptr && Inventory->IsValid() &&
		(LastInventoryGeneration != Inventory->GetGeneration() ||
		 LastInventoryLocalRevision != Inventory->GetLocalRevision()))
	{
		LastInventoryGeneration = Inventory->GetGeneration();
		LastInventoryLocalRevision = Inventory->GetLocalRevision();
		ReconcileStaging();
	}
	TryFinishReconciliation();
	EnsureWidget();
}

void UAcCraftingDomain::ApplyOperationResult(const FAcCraftingOperationResultState& Result)
{
	const bool bCurrentIdentity =
		Result.SubmittedBridgeEpoch == OperationBridgeEpoch &&
		Result.SubmittedPlayerEpoch == OperationPlayerEpoch;
	const bool bExpected = bCurrentIdentity &&
		(Result.RequestId == PendingRequestId || Result.RequestId == LastTimedOutRequestId);
	if (!bExpected)
	{
		if (PendingRequestId != 0u || LastTimedOutRequestId != 0u)
		{
			// A result nobody can tie to the salvage in flight: its outcome is unknown.
			SettleSalvage(UnconfirmedSalvageText(), EAcUiTone::Warning);
		}
		return;
	}
	if (Result.ErrorCode == AC_CRAFTING_ERROR_TIMEOUT)
	{
		// It may still complete: the session stays reserved for the late answer.
		LastTimedOutRequestId = Result.RequestId;
		PendingRequestId = 0u;
		PublishStaging(LOCTEXT("SalvageSlow", "Still waiting for the game to finish the salvage.").ToString());
		return;
	}
	PendingRequestId = 0u;
	LastTimedOutRequestId = 0u;
	if (Result.TerminalState == AC_CRAFTING_TERMINAL_SUCCEEDED)
	{
		StagedIids.Reset();
		const int32 Unsuitable = Result.UnsuitableIids.Num();
		const FText Summary = FormatSalvageSummary(FMath::Max(0, OperationItemCount - Unsuitable), Unsuitable,
			Result.Materials);
		if (Result.Materials.IsEmpty())
		{
			SettleSalvage(Summary.ToString(), Unsuitable > 0 ? EAcUiTone::Warning : EAcUiTone::Normal);
		}
		else
		{
			BeginReconciliation(Result, Summary.ToString());
		}
		return;
	}
	const bool bNothingSent = Result.TerminalState == AC_CRAFTING_TERMINAL_REJECTED ||
		Result.TerminalState == AC_CRAFTING_TERMINAL_INVALID_REQUEST ||
		Result.TerminalState == AC_CRAFTING_TERMINAL_UNAVAILABLE;
	SettleSalvage(bNothingSent && Result.ErrorCode != AC_CRAFTING_ERROR_LATE_RESULT_EXPIRED
		? LOCTEXT("SalvageNotSent", "The salvage didn't go through. Nothing was salvaged.").ToString()
		: UnconfirmedSalvageText(), EAcUiTone::Warning);
}

FText UAcCraftingDomain::FormatSalvageSummary(int32 Salvaged, int32 Unsuitable,
	const TArray<AcCraftingResultRow>& Materials)
{
	TArray<FText> Rows;
	for (const AcCraftingResultRow& Row : Materials)
	{
		Rows.Add(SalvageRowText(Row.units, Row.material));
	}
	FText Summary = Rows.IsEmpty()
		? LOCTEXT("SalvagedNothing", "Nothing was salvaged.")
		: FText::Format(LOCTEXT("Salvaged", "Salvaged {0}|plural(one=the item,other={0} items): {1}."),
			Salvaged, JoinTexts(Rows));
	if (Unsuitable > 0)
	{
		Summary = FText::Format(LOCTEXT("SalvagedUnsuitable",
			"{0} {1}|plural(one=One item,other={1} items) couldn't be salvaged."), Summary, Unsuitable);
	}
	return Summary;
}

void UAcCraftingDomain::SettleSalvage(FString Summary, EAcUiTone Tone)
{
	// Summary by value: a caller may pass the reconciliation's own summary, which this clears.
	ClearReconciliation();
	ClearOperationTracking();
	RecordSalvageResult(Summary);
	PublishStaging(Summary, Tone);
}

void UAcCraftingDomain::OnBridgeLost()
{
	LastSessionSeq = 0;
	PresentedSessionGeneration = 0;
	DismissedSessionGeneration = 0;
	StagedIids.Reset();
	ClearReconciliation();
	ClearOperationTracking();
	if (Model) Model->SetUnavailable();
}

void UAcCraftingDomain::ApplySession(const FAcCraftingSessionState& Session)
{
	const bool bSalvageOperationPending = PendingRequestId != 0u ||
		LastTimedOutRequestId != 0u || bReconciliationPending;
	const bool bOperationIdentityChanged = bSalvageOperationPending &&
		(OperationBridgeEpoch != Session.BridgeEpoch ||
		 OperationPlayerEpoch != Session.PlayerEpoch);
	if (bOperationIdentityChanged)
	{
		ClearReconciliation();
		ClearOperationTracking();
		StagedIids.Reset();
	}
	const bool bNewSession = PresentedSessionGeneration != Session.SessionGeneration;
	// Using an Ust again while Salvage is open starts a new salvage, and retail empties its list then
	// (gmSalvageUI::OpenSalvagePanel flushes it): the footer says why the items went.
	const bool bEmptiedByNewSession = bNewSession && !StagedIids.IsEmpty() && Model->IsValid() &&
		Model->IsSessionOpen() && Session.bOpen;
	if (bNewSession)
	{
		PresentedSessionGeneration = Session.SessionGeneration;
		StagedIids.Reset();
	}
	const bool bPresentedOpen = Session.bOpen && Session.ToolIid != 0u &&
		DismissedSessionGeneration != Session.SessionGeneration;
	Model->ReplaceSession(Session.BridgeEpoch, Session.PlayerEpoch, Session.PlayerIid,
		Session.SessionGeneration, Session.ToolIid, bPresentedOpen, Session.bStagingOnly);
	if (bOperationIdentityChanged)
	{
		RecordSalvageResult(UnconfirmedSalvageText());
		PublishStaging(UnconfirmedSalvageText(), EAcUiTone::Warning);
	}
	else if ((bNewSession && !IsOperationPending()) || Model->GetStatusMessage() == SalvagePausedText() ||
		(bPresentedOpen && Session.bStagingOnly && !IsOperationPending()))
	{
		// A new session starts with nothing to say (unless it emptied the list), and so does the end of a
		// pause. A pause says why (PublishStaging).
		PublishStaging(bEmptiedByNewSession ? NewSalvageEmptiedText() : FString());
	}
	else
	{
		// Only the staging may have changed: the status stays.
		PublishStaging(Model->GetStatusMessage(), StatusTone);
	}
}

bool UAcCraftingDomain::IsEligible(const FAcUiInventoryItem& Item, FString* OutReason) const
{
	auto Reject = [&](const FText& Reason)
	{
		if (OutReason != nullptr) *OutReason = Reason.ToString();
		return false;
	};
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen())
		return Reject(LOCTEXT("NoSession", "Use an Ust to start salvaging."));
	switch (AcCraftingStaging::GetLeafExclusion(Item, Model->GetToolIid()))
	{
	case AcCraftingStaging::ELeafExclusion::None: return true;
	case AcCraftingStaging::ELeafExclusion::ActiveTool:
		return Reject(LOCTEXT("ActiveTool", "You can't salvage the Ust you're using."));
	case AcCraftingStaging::ELeafExclusion::Equipped:
		return Reject(LOCTEXT("Equipped", "Take that off before salvaging it."));
	case AcCraftingStaging::ELeafExclusion::Container:
		return Reject(LOCTEXT("ContainerLeaf", "A pack can't be salvaged."));
	case AcCraftingStaging::ELeafExclusion::Protected:
		return Reject(LOCTEXT("Protected", "That item is marked protected."));
	case AcCraftingStaging::ELeafExclusion::Favorite:
		return Reject(LOCTEXT("Favorite", "That item is marked favorite."));
	case AcCraftingStaging::ELeafExclusion::FullBag:
		return Reject(LOCTEXT("FullBag", "That salvage bag is already full."));
	case AcCraftingStaging::ELeafExclusion::NoMaterial:
	case AcCraftingStaging::ELeafExclusion::InvalidIdentity:
	default:
		return Reject(LOCTEXT("Unsalvageable", "That can't be salvaged."));
	}
}

bool UAcCraftingDomain::PlanStaging(int64 Iid, TArray<int64>& OutStaging, FString& OutReason,
	FAcCraftingStageSkips* OutSkips) const
{
	OutStaging = StagedIids;
	OutReason.Reset();
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen())
	{
		OutReason = LOCTEXT("NoSession", "Use an Ust to start salvaging.").ToString();
		return false;
	}
	if (IsOperationPending())
	{
		OutReason = LOCTEXT("WaitForSalvage", "Wait for the salvage to finish.").ToString();
		return false;
	}
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	TArray<FAcUiInventoryItem> InventoryItems = Inventory != nullptr && Inventory->IsValid()
		? Inventory->GetItems() : TArray<FAcUiInventoryItem>();
	// The main pack is the player: its contents (and its side packs') stage as a pack's do.
	const bool bMainPack = Inventory != nullptr && Inventory->IsValid() && Iid > 0 &&
		Iid == static_cast<int64>(Inventory->GetPlayerIid());
	FAcUiInventoryItem Item;
	if (bMainPack)
	{
		Item.Iid = Iid;
		Item.bContainerSlot = true;
		InventoryItems.Add(Item);
	}
	else if (Inventory == nullptr || !Inventory->IsValid() || !Inventory->FindItem(Iid, Item))
	{
		OutReason = LOCTEXT("NotInPack", "That item isn't in your pack anymore.").ToString();
		return false;
	}
	bool bOptionSnapshotAvailable = false;
	const bool bAllowMultipleMaterials = ReadSalvageMultiple(bOptionSnapshotAvailable);
	const AcCraftingStaging::FMaterialSummary MaterialSummary =
		AcCraftingStaging::SummarizeMaterials(InventoryItems, StagedIids);
	if (!Item.bContainerSlot)
	{
		// One item that can't go counts once in a drop's summary.
		FAcCraftingStageSkips Refused;
		ON_SCOPE_EXIT
		{
			if (OutSkips != nullptr)
			{
				*OutSkips += Refused;
			}
		};
		if (StagedIids.Contains(Iid))
		{
			OutReason = LOCTEXT("AlreadyStaged", "That's already staged.").ToString();
			return false;
		}
		if (!IsEligible(Item, &OutReason))
		{
			Refused.Unsalvageable = 1;
			return false;
		}
		if ((Item.MetadataFlags & AC_INVENTORY_META_MATERIAL_WORKMANSHIP) == 0)
		{
			// Retail's accept rule needs the item's material (gmSalvageUI::IsItemSuitable), which the
			// client has once the item's object has loaded; until then it refuses, and so does this, saying why.
			Refused.Unsalvageable = 1;
			OutReason = LOCTEXT("DetailsLoading", "Wait a moment: that item's details are still loading.").ToString();
			return false;
		}
		if (!bAllowMultipleMaterials)
		{
			const int32 Material = AcCraftingStaging::GetLocallyClassifiedMaterial(Item);
			if (!MaterialSummary.bAllItemsFound || !MaterialSummary.bSingleKnownMaterial ||
				(Material != 0 && MaterialSummary.UnclassifiedItemCount > 0) ||
				(Material != 0 && MaterialSummary.KnownMaterial != 0 && Material != MaterialSummary.KnownMaterial))
			{
				Refused.OtherMaterial = 1;
				OutReason = OneMaterialRefusal();
				return false;
			}
		}
		if (StagedIids.Num() >= static_cast<int32>(AC_CRAFTING_MAX_ITEMS))
		{
			Refused.NoRoom = 1;
			OutReason = BatchLimitRefusal();
			return false;
		}
		OutStaging.Add(Iid);
		return true;
	}
	// A pack stages its salvageable contents, as retail's gmSalvageUI::AddContainedItems does: each item in
	// pack order, a pack inside it in its place, each judged as a single drop is (with Salvage Multiple off,
	// the staged material, else the first salvageable item's).
	const FText ContainerName = bMainPack ? LOCTEXT("MainPackName", "main pack") : FText::FromString(Item.Name);
	if (!Inventory->IsComplete())
	{
		OutReason = LOCTEXT("PackLoading", "Your pack is still loading. Try again in a moment.").ToString();
		return false;
	}
	if (!bAllowMultipleMaterials &&
		(!MaterialSummary.bAllItemsFound || !MaterialSummary.bSingleKnownMaterial ||
		 MaterialSummary.UnclassifiedItemCount > 0))
	{
		OutReason = OneMaterialRefusal();
		return false;
	}
	const AcCraftingStaging::FExpansion Expansion = AcCraftingStaging::ExpandCurrentLeaves(
		InventoryItems, Iid, Model->GetToolIid(), bAllowMultipleMaterials, MaterialSummary.KnownMaterial);
	if (!Expansion.bContainerFound || !Expansion.bHierarchyValid)
	{
		OutReason = LOCTEXT("PackUnreadable", "Your pack is still loading. Try again in a moment.").ToString();
		return false;
	}
	FAcCraftingStageSkips Skips;
	Skips.Unsalvageable = Expansion.ExcludedLeafCount + Expansion.UnclassifiedLeafCount;
	Skips.OtherMaterial = Expansion.OtherMaterialLeafCount;
	// Up to the room left: what does not fit stays out, and the summary says so.
	const int32 Room = FMath::Max(0, static_cast<int32>(AC_CRAFTING_MAX_ITEMS) - StagedIids.Num());
	int32 AlreadyStaged = 0;
	for (const int64 Leaf : Expansion.EligibleLeafIids)
	{
		if (StagedIids.Contains(Leaf))
		{
			++AlreadyStaged;
		}
		else if (OutStaging.Num() - StagedIids.Num() < Room)
		{
			OutStaging.Add(Leaf);
		}
		else
		{
			++Skips.NoRoom;
		}
	}
	if (OutSkips != nullptr)
	{
		*OutSkips += Skips;
	}
	if (OutStaging.Num() > StagedIids.Num())
	{
		return true;
	}
	OutReason = (Skips.NoRoom > 0 ? FText::FromString(BatchLimitRefusal())
		: AlreadyStaged > 0 ? FText::Format(LOCTEXT("ContainerAllStaged",
			"Everything in the {0} that can be salvaged is already staged."), ContainerName)
		: Skips.OtherMaterial > 0 ? FText::Format(LOCTEXT("ContainerOtherMaterial",
			"Nothing in the {0} matches the material you're salvaging."), ContainerName)
		: FText::Format(LOCTEXT("ContainerNothing", "Nothing in the {0} can be salvaged."), ContainerName)).ToString();
	return false;
}

FText UAcCraftingDomain::DescribeSkips(const FAcCraftingStageSkips& Skips)
{
	TArray<FText> Parts;
	if (Skips.OtherMaterial > 0)
	{
		Parts.Add(FText::Format(LOCTEXT("SkipsOtherMaterial",
			"{0}|plural(one=One item is,other={0} items are) another material (Salvage Multiple is off)."), Skips.OtherMaterial));
	}
	if (Skips.Unsalvageable > 0)
	{
		Parts.Add(FText::Format(LOCTEXT("SkipsUnsalvageable",
			"{0}|plural(one=One item,other={0} items) can't be salvaged."), Skips.Unsalvageable));
	}
	if (Skips.NoRoom > 0)
	{
		Parts.Add(FText::Format(LOCTEXT("SkipsNoRoom",
			"{0}|plural(one=One item,other={0} items) didn't fit: a salvage holds at most {1} items."),
			Skips.NoRoom, FText::AsNumber(AC_CRAFTING_MAX_ITEMS)));
	}
	FText Joined;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		Joined = Index == 0 ? Parts[Index] : FText::Format(LOCTEXT("JoinSentence", "{0} {1}"), Joined, Parts[Index]);
	}
	return Joined;
}

TFunction<bool(const FAcUiInventoryItem&)> UAcCraftingDomain::MakeInventoryDimRule() const
{
	const UAcInventoryDomain* InventoryDomain = GetInventoryDomain();
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen() || InventoryDomain == nullptr ||
		Inventory == nullptr || !Inventory->IsValid())
	{
		return TFunction<bool(const FAcUiInventoryItem&)>();
	}
	const bool bDimUnsalvageable = InventoryDomain->IsSalvageDimUnsalvageable();
	bool bOptionSnapshotAvailable = false;
	// Another material only while Salvage Multiple keeps a salvage to one, and only once something staged
	// says which (nothing staged dims nothing by this rule).
	const int32 KnownMaterial = InventoryDomain->IsSalvageDimOtherMaterials() && !ReadSalvageMultiple(bOptionSnapshotAvailable)
		? AcCraftingStaging::SummarizeMaterials(Inventory->GetItems(), StagedIids).KnownMaterial : 0;
	if (!bDimUnsalvageable && KnownMaterial == 0)
	{
		return TFunction<bool(const FAcUiInventoryItem&)>();
	}
	const int64 ToolIid = Model->GetToolIid();
	TSet<int64> Staged(StagedIids);
	return [bDimUnsalvageable, KnownMaterial, ToolIid, Staged = MoveTemp(Staged)](const FAcUiInventoryItem& Item)
	{
		// A pack stays lit (its contents may salvage), and so does what is already staged.
		if (Item.bContainerSlot || Item.bWielded || Staged.Contains(Item.Iid))
		{
			return false;
		}
		// The drop's own predicate: an item it would refuse whatever is staged.
		if (bDimUnsalvageable &&
			AcCraftingStaging::GetLeafExclusion(Item, ToolIid) != AcCraftingStaging::ELeafExclusion::None)
		{
			return true;
		}
		const int32 Material = AcCraftingStaging::GetLocallyClassifiedMaterial(Item);
		return KnownMaterial != 0 && Material != 0 && Material != KnownMaterial;
	};
}

bool UAcCraftingDomain::CanStage(int64 Iid, FString* OutReason) const
{
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FString Reason;
		const bool bAllowed = Model && Model->IsSessionOpen() && !IsOperationPending() &&
			Iid > 0 && Iid <= MAX_uint32 &&
			AcLobbyNativeCrafting::EditSalvage(*Lobby, PresentedSessionGeneration, static_cast<uint32>(Iid), true, true, Reason);
		if (OutReason)
		{
			*OutReason = MoveTemp(Reason);
		}
		return bAllowed;
	}
	TArray<int64> Planned;
	FString Reason;
	const bool bPlanned = PlanStaging(Iid, Planned, Reason, nullptr);
	if (OutReason != nullptr)
	{
		*OutReason = Reason;
	}
	return bPlanned && Planned.Num() > StagedIids.Num();
}

bool UAcCraftingDomain::CanStageAny(TConstArrayView<int64> Iids) const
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

bool UAcCraftingDomain::SetItemStaged(int64 Iid, bool bStaged, FString& OutReason, FAcCraftingStageSkips* OutSkips)
{
	OutReason.Reset();
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		if (!Model || !Model->IsSessionOpen() || IsOperationPending() || Iid <= 0 || Iid > MAX_uint32 ||
			!AcLobbyNativeCrafting::EditSalvage(*Lobby, PresentedSessionGeneration, static_cast<uint32>(Iid), bStaged, false, OutReason))
		{
			return false;
		}
		SyncNativeStaging(AcLobbyNativeCrafting::CopySalvagePanel(*Lobby));
		PublishStaging();
		return true;
	}
	if (bStaged)
	{
		TArray<int64> Planned;
		if (!PlanStaging(Iid, Planned, OutReason, OutSkips))
		{
			return false;
		}
		StagedIids = MoveTemp(Planned);
		PublishStaging();
		return true;
	}
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen())
	{
		OutReason = LOCTEXT("NoSession", "Use an Ust to start salvaging.").ToString();
		return false;
	}
	if (IsOperationPending())
	{
		OutReason = LOCTEXT("WaitForSalvage", "Wait for the salvage to finish.").ToString();
		return false;
	}
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	FAcUiInventoryItem Item;
	if (Inventory != nullptr && Inventory->IsValid() && Inventory->FindItem(Iid, Item) && Item.bContainerSlot)
	{
		const AcCraftingStaging::FExpansion Expansion = AcCraftingStaging::ExpandCurrentLeaves(
			Inventory->GetItems(), Iid, Model->GetToolIid(), true);
		TArray<int64> Reduced;
		AcCraftingStaging::TryApplyExpansion(StagedIids, Expansion.EligibleLeafIids, false,
			static_cast<int32>(AC_CRAFTING_MAX_ITEMS), Reduced);
		const bool bChanged = Reduced.Num() != StagedIids.Num();
		StagedIids = MoveTemp(Reduced);
		PublishStaging();
		return bChanged;
	}
	// An item gone from the pack still leaves the staging.
	const bool bRemoved = StagedIids.Remove(Iid) > 0;
	PublishStaging();
	return bRemoved;
}

void UAcCraftingDomain::ClearStaging()
{
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		FString Unused;
		for (const int64 Iid : StagedIids)
		{
			AcLobbyNativeCrafting::EditSalvage(*Lobby, PresentedSessionGeneration, static_cast<uint32>(Iid), false, false, Unused);
		}
	}
	StagedIids.Reset();
	PublishStaging();
}

void UAcCraftingDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	// Opened only by a crafting session; the frame's close, Escape and ac_ui all close it here.
	const TWeakObjectPtr<UAcCraftingDomain> Weak(this);
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcCraftingDomain* Domain = Weak.Get();
		if (Domain == nullptr || Domain->CloseForPlayer() == EAcCraftingClose::NothingOpen)
		{
			return false;
		}
		Outcome.Via = TEXT("UAcCraftingDomain::CloseForPlayer");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("CraftingSalvage"), MoveTemp(Hooks));
}

EAcCraftingClose UAcCraftingDomain::CloseForPlayer()
{
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen())
	{
		return EAcCraftingClose::NothingOpen;
	}
	// A salvage in flight keeps its tracking: its result still lands in the history.
	DismissSession();
	return EAcCraftingClose::Closed;
}

void UAcCraftingDomain::DismissSession()
{
	if (Model == nullptr) return;
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		AcLobbyNativeCrafting::CloseSalvage(*Lobby, PresentedSessionGeneration);
	}
	DismissedSessionGeneration = static_cast<uint32>(Model->GetSessionGeneration());
	StagedIids.Reset();
	Model->SetPresentedOpen(false);
	PublishStaging(IsOperationPending() ? Model->GetStatusMessage() : FString(), StatusTone);
}

void UAcCraftingDomain::RecordSalvageResult(const FString& Status)
{
	if (Model == nullptr || Status.IsEmpty()) return;
	Model->AppendResultHistory(Status);
}

// ADR 0040: the explicit destructive confirmation. What comes out is the server's to decide, and a full pack can
// lose some of it.
static FText SalvageQuestion(int32 ItemCount, const FString& FirstName)
{
	return FText::Format(LOCTEXT("SalvageQuestion",
		"Salvage {0}|plural(one=the {1},other={0} items)? {0}|plural(one=It is,other=They are) destroyed. "
		"If your pack is full, some salvage may be lost."),
		ItemCount, FText::FromString(FirstName));
}

EAcCraftingSubmit UAcCraftingDomain::ValidateSalvage(bool bConfirmed, FText& OutText) const
{
	OutText = FText::GetEmpty();
	if (IsOperationPending())
	{
		OutText = LOCTEXT("WaitForSalvage", "Wait for the salvage to finish.");
		return EAcCraftingSubmit::Refused;
	}
	if (Model == nullptr || !Model->IsValid() || !Model->IsSessionOpen() || StagedIids.IsEmpty())
	{
		OutText = AcShellGamepad::ForDevice(LOCTEXT("NothingStaged", "Drag items here to salvage them."),
			LOCTEXT("NothingStagedPad", "Press A on items in your inventory to add them."));
		return EAcCraftingSubmit::Refused;
	}
	if (Model->IsStagingOnly())
	{
		OutText = LOCTEXT("SalvagePaused",
			"Salvage is paused while the game reconnects. You can still add items.");
		return EAcCraftingSubmit::Refused;
	}
	if (StagedIids.Num() > GetMaxStagedItems())
	{
		OutText = FText::FromString(BatchLimitRefusal());
		return EAcCraftingSubmit::Refused;
	}
	UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (Inventory == nullptr || !Inventory->IsValid())
	{
		OutText = LOCTEXT("PackLoading", "Your pack is still loading. Try again in a moment.");
		return EAcCraftingSubmit::Refused;
	}
	if (Inventory->IsOperationPending())
	{
		OutText = LOCTEXT("InventoryBusy", "Wait for your pack to finish moving items.");
		return EAcCraftingSubmit::Refused;
	}
	if (GetNativeLobby())
	{
		// The native session checked each item as it took it into the strip; the player is still asked first, and an
		// item that left the pack, even while the question was open, refuses the salvage.
		FAcUiInventoryItem First;
		for (int32 Index = StagedIids.Num() - 1; Index >= 0; --Index)
		{
			if (!Inventory->FindItem(StagedIids[Index], First))
			{
				OutText = LOCTEXT("StagedGone", "A staged item isn't in your pack anymore.");
				return EAcCraftingSubmit::Refused;
			}
		}
		if (bConfirmed)
		{
			return EAcCraftingSubmit::Submitted;
		}
		OutText = SalvageQuestion(StagedIids.Num(), First.Name);
		return EAcCraftingSubmit::NeedsConfirmation;
	}
	FAcUiInventoryItem Tool;
	if (!Inventory->FindItem(Model->GetToolIid(), Tool))
	{
		OutText = LOCTEXT("ToolGone", "The Ust isn't in your pack anymore.");
		return EAcCraftingSubmit::Refused;
	}
	TArray<FAcUiInventoryItem> ValidatedItems;
	ValidatedItems.Reserve(StagedIids.Num());
	for (int64 Iid : StagedIids)
	{
		FAcUiInventoryItem Item;
		FString Reason;
		if (!Inventory->FindItem(Iid, Item))
		{
			OutText = LOCTEXT("StagedGone", "A staged item isn't in your pack anymore.");
			return EAcCraftingSubmit::Refused;
		}
		if (!IsEligible(Item, &Reason))
		{
			OutText = FText::FromString(Reason);
			return EAcCraftingSubmit::Refused;
		}
		ValidatedItems.Add(Item);
	}
	bool bOptionSnapshotAvailable = false;
	const bool bAllowMultipleMaterials = ReadSalvageMultiple(bOptionSnapshotAvailable);
	if (!bAllowMultipleMaterials)
	{
		const AcCraftingStaging::FMaterialSummary MaterialSummary =
			AcCraftingStaging::SummarizeMaterials(ValidatedItems, StagedIids);
		if (!MaterialSummary.bSingleKnownMaterial ||
			(ValidatedItems.Num() > 1 && MaterialSummary.UnclassifiedItemCount > 0))
		{
			OutText = FText::FromString(OneMaterialRefusal());
			return EAcCraftingSubmit::Refused;
		}
	}
	if (!bConfirmed)
	{
		OutText = SalvageQuestion(ValidatedItems.Num(), ValidatedItems[0].Name);
		return EAcCraftingSubmit::NeedsConfirmation;
	}
	return EAcCraftingSubmit::Submitted;
}

EAcCraftingSubmit UAcCraftingDomain::SubmitSalvage(bool bConfirmed, FText& OutText)
{
	const EAcCraftingSubmit Verdict = ValidateSalvage(bConfirmed, OutText);
	if (Verdict != EAcCraftingSubmit::Submitted)
	{
		return Verdict;
	}
	// ValidateSalvage found the pack.
	UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (UAcLobbyDomain* Lobby = GetNativeLobby())
	{
		const FAcCraftingOperationRequest Request = MakeOperationRequest(*Inventory);
		if (AcLobbyNativeCrafting::RequestSalvage(*Lobby, {Request.RequestId, Request.SessionGeneration}, Request.BridgeEpoch) !=
			EAcNativeGameplayResult::Queued)
		{
			OutText = LOCTEXT("NotConnected", "Salvage isn't available right now.");
			return EAcCraftingSubmit::Refused;
		}
		BeginOperation(Request, *Inventory);
		return EAcCraftingSubmit::Submitted;
	}
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (Inventory == nullptr || Writer == nullptr || !Writer->EnsureOpen())
	{
		OutText = LOCTEXT("NotConnected", "Salvage isn't available right now.");
		return EAcCraftingSubmit::Refused;
	}
	const FAcCraftingOperationRequest Request = MakeOperationRequest(*Inventory);
	uint32 RequestSeq = 0u;
	if (!Writer->SubmitCraftingOperation(Request, RequestSeq))
	{
		OutText = LOCTEXT("WaitForSalvage", "Wait for the salvage to finish.");
		return EAcCraftingSubmit::Refused;
	}
	BeginOperation(Request, *Inventory);
	return EAcCraftingSubmit::Submitted;
}

FAcCraftingOperationRequest UAcCraftingDomain::MakeOperationRequest(const UAcUiInventoryModel& Inventory)
{
	FAcCraftingOperationRequest Request;
	Request.RequestId = (static_cast<uint64>(Model ? Model->PlayerEpoch : 0u) << 32) | NextRequestCounter++;
	if (Request.RequestId == 0u)
	{
		Request.RequestId = 1u;
	}
	if (Model)
	{
		Request.BridgeEpoch = Model->BridgeEpoch;
		Request.PlayerEpoch = Model->PlayerEpoch;
		Request.SessionGeneration = static_cast<uint32>(Model->GetSessionGeneration());
		Request.ToolIid = static_cast<uint32>(Model->GetToolIid());
	}
	Request.InventoryGeneration = static_cast<uint64>(Inventory.GetGeneration());
	Request.Flags = AC_CRAFTING_REQUEST_CAPACITY_CONFIRMED;
	for (const int64 Iid : StagedIids)
	{
		Request.ItemIids.Add(static_cast<uint32>(Iid));
	}
	return Request;
}

void UAcCraftingDomain::BeginOperation(const FAcCraftingOperationRequest& Request, const UAcUiInventoryModel& Inventory)
{
	// The pack's bags as the salvage leaves: its arrival is read against them.
	bool bCapturedBaselineComplete = false;
	OperationBagBaseline = AcCraftingReconciliation::CaptureBags(Inventory.GetItems(), bCapturedBaselineComplete);
	PendingRequestId = Request.RequestId;
	OperationBridgeEpoch = Request.BridgeEpoch;
	OperationPlayerEpoch = Request.PlayerEpoch;
	OperationInventoryGeneration = static_cast<int64>(Request.InventoryGeneration);
	OperationItemCount = Request.ItemIids.Num();
	bOperationBaselineComplete = Inventory.IsComplete() && bCapturedBaselineComplete;
	PublishStaging(LOCTEXT("Salvaging", "Salvaging...").ToString());
}

bool UAcCraftingDomain::BeginFixtureSalvage(FText& OutText)
{
	OutText = FText::GetEmpty();
	if (AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		OutText = FText::FromString(TEXT("a fixture salvage needs a Harness section (AC_BRIDGE_TEST_SECTION)"));
		return false;
	}
	UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (ValidateSalvage(true, OutText) != EAcCraftingSubmit::Submitted || Inventory == nullptr)
	{
		return false;
	}
	// Never sent: the writer opens nothing on a Harness section, so the salvage stays in flight until
	// SettleFixtureSalvage answers it.
	BeginOperation(MakeOperationRequest(*Inventory), *Inventory);
	return true;
}

bool UAcCraftingDomain::SettleFixtureSalvage(int32 Units, FText& OutText)
{
	OutText = FText::GetEmpty();
	if (AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		OutText = FText::FromString(TEXT("a fixture result needs a Harness section (AC_BRIDGE_TEST_SECTION)"));
		return false;
	}
	if (PendingRequestId == 0u)
	{
		OutText = FText::FromString(TEXT("no salvage is in flight"));
		return false;
	}
	// A success in the first staged item's material, settled as delivered (a real one waits for the
	// pack's next generation to show the bags).
	AcCraftingResultRow Row{};
	FAcUiInventoryItem First;
	const UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (Inventory && !StagedIids.IsEmpty() && Inventory->FindItem(StagedIids[0], First))
	{
		Row.material = static_cast<uint32>(FMath::Max(0, First.Material));
	}
	Row.units = static_cast<uint32>(FMath::Max(1, Units));
	const FText Summary = FormatSalvageSummary(OperationItemCount, 0, {Row});
	StagedIids.Reset();
	SettleSalvage(Summary.ToString(), EAcUiTone::Normal);
	return true;
}

void UAcCraftingDomain::BeginReconciliation(const FAcCraftingOperationResultState& Result,
	const FString& ResultSummary)
{
	bReconciliationPending = true;
	ReconciliationExpected = Result.Materials;
	ReconciliationResultSummary = ResultSummary;
	ReconciliationDeadlineSeconds = FPlatformTime::Seconds() + GAcSalvageReconciliationTimeoutSeconds;
	ReconciliationObservedInventoryGeneration = static_cast<int64>(Result.ObservedInventoryGeneration);
	LastReconciledInventoryGeneration = 0;
	bReconciliationSnapshotObserved = false;
	ReconciliationBest = AcCraftingReconciliation::FResult();
	ReconciliationBest.bCompleteEvidence = false;
	// The result is known; the window waits for the salvage to reach the pack before it says so.
	ReconciliationStatus = LOCTEXT("Salvaging", "Salvaging...").ToString();
	PublishStaging(ReconciliationStatus);
}

void UAcCraftingDomain::TryFinishReconciliation()
{
	if (!bReconciliationPending) return;
	UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (Inventory != nullptr && Inventory->IsValid() && Inventory->IsComplete() &&
		AcCraftingReconciliation::ShouldInspectGeneration(OperationInventoryGeneration,
			ReconciliationObservedInventoryGeneration, Inventory->GetGeneration()) &&
		Inventory->GetGeneration() != LastReconciledInventoryGeneration)
	{
		LastReconciledInventoryGeneration = Inventory->GetGeneration();
		bool bCurrentComplete = false;
		const TArray<AcCraftingReconciliation::FBagObservation> Current =
			AcCraftingReconciliation::CaptureBags(Inventory->GetItems(), bCurrentComplete);
		const AcCraftingReconciliation::FResult Reconciled = AcCraftingReconciliation::Reconcile(
			ReconciliationExpected, OperationBagBaseline, bOperationBaselineComplete, Current, bCurrentComplete);
		bReconciliationSnapshotObserved = true;
		AcCraftingReconciliation::MergeBest(ReconciliationBest, Reconciled);
		if (!Reconciled.HasPotentiallyUndelivered())
		{
			SettleSalvage(ReconciliationResultSummary, EAcUiTone::Normal);
			return;
		}
	}
	if (FPlatformTime::Seconds() < ReconciliationDeadlineSeconds)
	{
		return;
	}
	FText Summary = FText::FromString(ReconciliationResultSummary);
	EAcUiTone Tone = EAcUiTone::Normal;
	if (!bReconciliationSnapshotObserved || !ReconciliationBest.bCompleteEvidence)
	{
		Summary = FText::Format(LOCTEXT("SalvageArrivalUnseen",
			"{0} Check your pack: the salvage wasn't seen arriving."), Summary);
		Tone = EAcUiTone::Warning;
	}
	else if (ReconciliationBest.HasPotentiallyUndelivered())
	{
		TArray<FText> Missing;
		for (const AcCraftingReconciliation::FDeliveryRow& Row : ReconciliationBest.Rows)
		{
			if (Row.ObservedUnits < Row.ExpectedUnits)
			{
				Missing.Add(SalvageRowText(Row.ExpectedUnits - Row.ObservedUnits, Row.Material));
			}
		}
		Summary = FText::Format(LOCTEXT("SalvageLost",
			"{0} Some salvage didn't reach your pack: {1}."), Summary, JoinTexts(Missing));
		Tone = EAcUiTone::Warning;
	}
	SettleSalvage(Summary.ToString(), Tone);
}

void UAcCraftingDomain::ClearOperationTracking()
{
	PendingRequestId = 0u;
	LastTimedOutRequestId = 0u;
	OperationBridgeEpoch = 0u;
	OperationPlayerEpoch = 0u;
	OperationInventoryGeneration = 0;
	OperationItemCount = 0;
	bOperationBaselineComplete = false;
	OperationBagBaseline.Reset();
}

void UAcCraftingDomain::ClearReconciliation()
{
	bReconciliationPending = false;
	ReconciliationDeadlineSeconds = 0.0;
	ReconciliationObservedInventoryGeneration = 0;
	LastReconciledInventoryGeneration = 0;
	bReconciliationSnapshotObserved = false;
	ReconciliationStatus.Reset();
	ReconciliationResultSummary.Reset();
	ReconciliationExpected.Reset();
	ReconciliationBest = AcCraftingReconciliation::FResult();
}

void UAcCraftingDomain::ReconcileStaging()
{
	UAcUiInventoryModel* Inventory = GetInventoryModel();
	if (Inventory == nullptr || !Inventory->IsValid())
	{
		StagedIids.Reset();
		PublishStaging(Model != nullptr ? Model->GetStatusMessage() : FString(), StatusTone);
		return;
	}
	const int32 Before = StagedIids.Num();
	for (int32 Index = StagedIids.Num() - 1; Index >= 0; --Index)
	{
		FAcUiInventoryItem Item;
		if (!Inventory->FindItem(StagedIids[Index], Item) || !IsEligible(Item))
			StagedIids.RemoveAt(Index);
	}
	if (StagedIids.Num() != Before && Model != nullptr)
	{
		// The status (a result, "Salvaging...") stays: only the staged items changed.
		PublishStaging(Model->GetStatusMessage(), StatusTone);
	}
}

void UAcCraftingDomain::PublishStaging(const FString& Status, EAcUiTone Tone)
{
	if (Model == nullptr) return;
	const bool bReconciling = Status.IsEmpty() && bReconciliationPending && !ReconciliationStatus.IsEmpty();
	// While the transport recovers, Salvage stays off: the pause keeps saying why through staging changes.
	const bool bPaused = Status.IsEmpty() && !bReconciling && Model->IsValid() && Model->IsSessionOpen() &&
		Model->IsStagingOnly() && !IsOperationPending();
	StatusTone = bReconciling ? EAcUiTone::Normal : bPaused ? EAcUiTone::Warning : Tone;
	Model->ReplaceStaging(StagedIids, bReconciling ? ReconciliationStatus : bPaused ? SalvagePausedText() : Status);
}

void UAcCraftingDomain::EnsureWidget()
{
	if (Widget != nullptr) return;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr) return;
	Widget = CreateWidget<UAcCraftingWidget>(World, UAcCraftingWidget::StaticClass());
	if (Widget != nullptr)
	{
		Widget->SetCraftingDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, Widget);
	}
}

void UAcCraftingDomain::TeardownWidget()
{
	if (Widget == nullptr) return;
	Widget->RemoveFromParent();
	Widget->SetCraftingDomain(nullptr);
	Widget = nullptr;
}

#undef LOCTEXT_NAMESPACE
