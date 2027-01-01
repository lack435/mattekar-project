#include "AcActionBarDomain.h"

#include "AcInputActionCatalog.h"

#include "AcActionBar.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeInput.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeSubsystem.h"
#include "AcUiWindowManager.h"
#include "AcFrameContext.h"
#include "AcHudVisibility.h"
#include "AcInventoryDomain.h"
#include "AcInventoryHelpers.h"
#include "AcUiInventoryModel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "AcUiModel.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcNotificationsDomain.h"
#include "AcShellGamepad.h"
#include "AcSpellBarWindows.h"
#include "AcSpellIconArt.h"
#include "HAL/PlatformTime.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Json.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/AcManifest.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif
#include "Widgets/SWidget.h"

static TAutoConsoleVariable<int32> CVarActionBar(
	TEXT("ac.ActionBar"), 1,
	TEXT("Show the native client-authored mutually exclusive action bar. 0 disables it."),
	ECVF_Default);

namespace
{
	struct FAcPreparedActionBarIcons
	{
		TMap<uint32, UTexture2D*> Icons;
		TArray<TStrongObjectPtr<UTexture2D>> StrongTextures;
		TMap<uint32, FString> CandidateIdentities;
		TMap<uint32, uint64> CatalogEpochs;
		TSharedPtr<FStreamableHandle> LoadHandle;
	};

	struct FAcActionBarLoadOperation
	{
		FMattekarRenditionPrepareContext Context;
		TArray<uint32> IconIds;
		TArray<FSoftObjectPath> Paths;
		TArray<FString> CandidateIdentities;
		TArray<uint64> CatalogEpochs;
		TArray<bool> CatalogCandidates;
		TSharedPtr<FStreamableHandle> LoadHandle;
	};

	bool IsCurrentIconPlan(
		const FString& CandidateIdentity,
		uint64 CatalogEpoch,
		const FString& PlannedIdentity,
		uint64 PlannedEpoch)
	{
		return FMattekarRenditionCachePolicy::IsReusable(
			CandidateIdentity, CatalogEpoch, PlannedIdentity, PlannedEpoch);
	}

	bool ShouldAcceptDirectIconCompletion(
		bool bTransitionActive,
		const FString& CandidateIdentity,
		uint64 CatalogEpoch,
		const FString& PlannedIdentity,
		uint64 PlannedEpoch)
	{
		return !bTransitionActive && IsCurrentIconPlan(
			CandidateIdentity, CatalogEpoch, PlannedIdentity, PlannedEpoch);
	}

	bool IsCurrentPrepareCompletion(
		uint64 Token,
		uint64 LatestToken,
		bool bTransitionActive,
		uint64 ActiveToken)
	{
		return Token == LatestToken && bTransitionActive && Token == ActiveToken;
	}

	bool ShouldRunDeferredIconRefresh(bool bRefreshPending, bool bTransitionActive)
	{
		return bRefreshPending && !bTransitionActive;
	}
}

class FAcActionBarRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcActionBarRenditionParticipant>
{
public:
	explicit FAcActionBarRenditionParticipant(UAcActionBarDomain& InOwner)
		: Owner(&InOwner), ParticipantId(*FString::Printf(
			TEXT("Ac.ActionBar.SpellIcons.%u"), InOwner.GetUniqueID()))
	{
	}

	FName GetParticipantId() const override
	{
		return ParticipantId;
	}

	uint8 GetFamilyMask() const override
	{
		return static_cast<uint8>(
			1u << static_cast<uint8>(EMattekarRenditionFamily::InterfaceArt));
	}

	void GetResidentKeys(TArray<uint64>& OutKeys) const override
	{
		OutKeys.Reset();
		if (const UAcActionBarDomain* Domain = Owner.Get())
		{
			OutKeys.Reserve(Domain->LoadedIcons.Num());
			for (const TPair<uint32, TObjectPtr<UTexture2D>>& Entry : Domain->LoadedIcons)
			{
				OutKeys.Add(Entry.Key);
			}
			OutKeys.Sort();
		}
	}

	void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override
	{
		UAcActionBarDomain* Domain = Owner.Get();
		if (!Domain || !Domain->IconStreamableManager)
		{
			Failed(TEXT("ActionBarOwnerUnavailable"));
			return;
		}
		TSharedRef<FAcActionBarLoadOperation> Operation =
			MakeShared<FAcActionBarLoadOperation>();
		Operation->Context = Context;
		for (uint64 ResidentKey : Context.ResidentKeys)
		{
			if (ResidentKey == 0 || ResidentKey > MAX_uint32)
			{
				Failed(TEXT("ActionBarResidentKeyInvalid"));
				return;
			}
			FSoftObjectPath Path;
			FString CandidateIdentity;
			uint64 CatalogEpoch = 0;
			bool bCatalogCandidate = false;
			// Interface Art is a per-target family whose GLOBAL effective rendition is
			// pinned Classic (only Environment/Water elevate globally), so this transition's
			// Context.ProposedEffective.Get(InterfaceArt) is always Classic and would reject
			// an installed Restored provider here. Resolve at the player's REQUESTED Interface
			// Art rendition instead -- identical to the direct-resolution paths -- and let
			// BuildIconPlan/ResolveAcPortalIcon walk down to Classic when no higher provider
			// exists (ADR 0027 P3 Restored icon slice).
			if (!Domain->BuildIconPlan(
					static_cast<uint32>(ResidentKey),
					Domain->GetRequestedInterfaceArtRendition(),
					Context.AttemptIndex, Path, CandidateIdentity,
					CatalogEpoch, bCatalogCandidate))
			{
				// The existing owner presents no icon when its Classic manifest has no row.
				continue;
			}
			Operation->IconIds.Add(static_cast<uint32>(ResidentKey));
			Operation->Paths.Add(Path);
			Operation->CandidateIdentities.Add(MoveTemp(CandidateIdentity));
			Operation->CatalogEpochs.Add(CatalogEpoch);
			Operation->CatalogCandidates.Add(bCatalogCandidate);
		}

		const uint64 Token = Context.TransactionToken;
		const uint64 OperationKey = (Token << 8) |
			static_cast<uint8>(Context.AttemptIndex);
		LatestOperationKey = OperationKey;
		for (auto Iterator = Operations.CreateIterator(); Iterator; ++Iterator)
		{
			if (Iterator.Key() != OperationKey)
			{
				Iterator.RemoveCurrent();
			}
		}
		for (auto Iterator = Prepared.CreateIterator(); Iterator; ++Iterator)
		{
			if (Iterator.Key() != Token)
			{
				Iterator.RemoveCurrent();
			}
		}
		Operations.Add(OperationKey, Operation);
		if (Operation->Paths.IsEmpty())
		{
			Operations.Remove(OperationKey);
			Prepared.Add(Token, FAcPreparedActionBarIcons{});
			TSharedRef<FMattekarRenditionPreparedHandle> Handle =
				MakeShared<FMattekarRenditionPreparedHandle>();
			Handle->PayloadIdentity = Token;
			Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
			Ready(Handle);
			return;
		}

		TWeakPtr<FAcActionBarRenditionParticipant> WeakThis = AsShared();
		// The prepare runs against the transaction deadline: load ahead of bulk world
		// streaming, which can queue hundreds of packages at startup (#3971).
		Operation->LoadHandle = Domain->IconStreamableManager->RequestAsyncLoad(
			Operation->Paths,
			FStreamableDelegate::CreateLambda(
				[WeakThis, OperationKey, Token,
				 Ready, Failed]() mutable
				{
					if (TSharedPtr<FAcActionBarRenditionParticipant> Participant = WeakThis.Pin())
					{
						Participant->CompletePrepare(
							OperationKey, Token, MoveTemp(Ready), MoveTemp(Failed));
					}
				}),
			FStreamableManager::AsyncLoadHighPriority);
		if (!Operation->LoadHandle.IsValid())
		{
			Operations.Remove(OperationKey);
			Failed(TEXT("ActionBarAsyncLoadNotStarted"));
		}
	}

	bool RebaseContinuity(
		const FMattekarRenditionPrepareContext&,
		const FMattekarRenditionPreparedHandle&) override
	{
		return Owner.IsValid();
	}

	void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle&) override
	{
		UAcActionBarDomain* Domain = Owner.Get();
		FAcPreparedActionBarIcons Staged;
		if (!Domain || !Prepared.RemoveAndCopyValue(Context.TransactionToken, Staged))
		{
			return;
		}
		for (uint64 ResidentKey : Context.ResidentKeys)
		{
			if (ResidentKey == 0 || ResidentKey > MAX_uint32)
			{
				continue;
			}
			const uint32 IconId = static_cast<uint32>(ResidentKey);
			Domain->LoadedIcons.Remove(IconId);
			Domain->LoadedIconCandidateIdentities.Remove(IconId);
			Domain->LoadedIconCatalogEpochs.Remove(IconId);
			if (UTexture2D* const* Texture = Staged.Icons.Find(IconId))
			{
				Domain->LoadedIcons.Add(IconId, *Texture);
				Domain->LoadedIconCandidateIdentities.Add(
					IconId, Staged.CandidateIdentities.FindChecked(IconId));
				Domain->LoadedIconCatalogEpochs.Add(
					IconId, Staged.CatalogEpochs.FindChecked(IconId));
			}
		}
		Operations.Remove((Context.TransactionToken << 8) |
			static_cast<uint8>(Context.AttemptIndex));
		if ((LatestOperationKey >> 8) == Context.TransactionToken)
		{
			LatestOperationKey = 0;
		}
		Domain->RefreshActionBarIcons();
	}

	void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override
	{
		TSharedPtr<FAcActionBarLoadOperation> Operation;
		Operations.RemoveAndCopyValue((Context.TransactionToken << 8) |
			static_cast<uint8>(Context.AttemptIndex), Operation);
		if (Operation.IsValid() && Operation->LoadHandle.IsValid())
		{
			Operation->LoadHandle->CancelHandle();
			Operation->LoadHandle.Reset();
		}
		Prepared.Remove(Context.TransactionToken);
		if ((LatestOperationKey >> 8) == Context.TransactionToken)
		{
			LatestOperationKey = 0;
		}
		Acknowledge();
	}

private:
	friend class FAcActionBarRenditionParticipantStateTest;

	void CompletePrepare(
		uint64 OperationKey,
		uint64 Token,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed)
	{
		auto ReportStale = [Token, &Ready]()
		{
			TSharedRef<FMattekarRenditionPreparedHandle> StaleHandle =
				MakeShared<FMattekarRenditionPreparedHandle>();
			StaleHandle->PayloadIdentity = Token;
			StaleHandle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
			Ready(StaleHandle);
		};
		TSharedPtr<FAcActionBarLoadOperation> Operation;
		if (!Operations.RemoveAndCopyValue(OperationKey, Operation) || !Operation.IsValid())
		{
			return;
		}
		UAcActionBarDomain* Domain = Owner.Get();
		bool bHasTransitionState = Domain && Domain->RenditionSubsystem;
		bool bTransitionActive = bHasTransitionState &&
			Domain->RenditionSubsystem->IsTransitionActive();
		FMattekarRenditionStatusSnapshot Status = bHasTransitionState
			? Domain->RenditionSubsystem->GetStatusSnapshot()
			: FMattekarRenditionStatusSnapshot();
#if WITH_DEV_AUTOMATION_TESTS
		if (bUseTestTransitionState)
		{
			bHasTransitionState = true;
			bTransitionActive = bTestTransitionActive;
			Status = TestTransitionStatus;
		}
#endif
		if (!Domain || !bHasTransitionState || !IsCurrentPrepareCompletion(
				OperationKey, LatestOperationKey,
				bTransitionActive,
				(static_cast<uint64>(Status.TransactionToken) << 8) |
					static_cast<uint8>(Status.AttemptIndex)))
		{
			ReportStale();
			return;
		}
		FAcPreparedActionBarIcons Staged;
		Staged.LoadHandle = Operation->LoadHandle;
		uint64 StrongBytes = 0;
		for (int32 Index = 0; Index < Operation->IconIds.Num(); ++Index)
		{
			UTexture2D* Texture = Cast<UTexture2D>(Operation->Paths[Index].ResolveObject());
			if (!Texture && Operation->CatalogCandidates[Index])
			{
				Domain->RecordFailedCatalogCandidate(
					Operation->IconIds[Index], Operation->CandidateIdentities[Index],
					Operation->CatalogEpochs[Index]);
				Failed(TEXT("SpellIconCatalogCandidateLoadFailed"));
				return;
			}
			if (Texture)
			{
				const uint32 IconId = Operation->IconIds[Index];
				Staged.Icons.Add(IconId, Texture);
				Staged.StrongTextures.Emplace(Texture);
				StrongBytes += FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Texture);
				Staged.CandidateIdentities.Add(
					IconId, Operation->CandidateIdentities[Index]);
				Staged.CatalogEpochs.Add(IconId, Operation->CatalogEpochs[Index]);
			}
		}
		FMattekarRenditionCacheUsage Addition;
		Addition.Entries = Staged.Icons.Num();
		Addition.StrongReferenceBytes = StrongBytes;
		if (FMattekarRenditionCachePolicy::CheckAdmission({}, Addition) !=
			EMattekarRenditionCachePressure::None)
		{
			Failed(TEXT("ActionBarCachePressure"));
			return;
		}
		Prepared.Add(Token, MoveTemp(Staged));
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle) +
			Operation->IconIds.Num() * sizeof(UTexture2D*);
		Ready(Handle);
	}

	TWeakObjectPtr<UAcActionBarDomain> Owner;
	FName ParticipantId;
	TMap<uint64, TSharedPtr<FAcActionBarLoadOperation>> Operations;
	TMap<uint64, FAcPreparedActionBarIcons> Prepared;
	uint64 LatestOperationKey = 0;
#if WITH_DEV_AUTOMATION_TESTS
	bool bUseTestTransitionState = false;
	bool bTestTransitionActive = false;
	FMattekarRenditionStatusSnapshot TestTransitionStatus;
#endif
};

void UAcActionBarDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	RenditionSubsystem = Owner.GetWorld() && Owner.GetWorld()->GetGameInstance()
		? Owner.GetWorld()->GetGameInstance()->GetSubsystem<UMattekarRenditionSubsystem>()
		: nullptr;
	ResolvedActionBarClass = nullptr;
	bActionBarClassResolved = false;
	LoadedIcons.Reset();
	SpellIconRims.Reset();
	SpellIconRimLookup.Reset();
	LoadedIconCandidateIdentities.Reset();
	LoadedIconCatalogEpochs.Reset();
	FailedIconCandidateIdentities.Reset();
	FailedIconCatalogEpoch = 0;
	PendingIconLoads.Reset();
	bIconRefreshPendingAfterTransition = false;
	IconStreamableManager = MakePimpl<FStreamableManager>();
	RegisterRenditionParticipant();
	EnsureSpellBarWindows();
}

UAcSpellBarWindows& UAcActionBarDomain::EnsureSpellBarWindows()
{
	if (SpellBarWindows == nullptr)
	{
		SpellBarWindows = NewObject<UAcSpellBarWindows>(this);
		SpellBarWindows->Bind(*this);
	}
	return *SpellBarWindows;
}

void UAcActionBarDomain::Deinitialize()
{
	UnregisterRenditionParticipant();
	TeardownActionBar();
	SpellBarWindows = nullptr;
	PendingIconLoads.Reset();
	IconStreamableManager.Reset();
	LoadedIcons.Reset();
	SpellIconRims.Reset();
	SpellIconRimLookup.Reset();
	LoadedIconCandidateIdentities.Reset();
	LoadedIconCatalogEpochs.Reset();
	FailedIconCandidateIdentities.Reset();
	FailedIconCatalogEpoch = 0;
	bIconRefreshPendingAfterTransition = false;
	ResolvedActionBarClass = nullptr;
	bActionBarClassResolved = false;
	RenditionSubsystem = nullptr;
	Notifications = nullptr;
	Subsystem = nullptr;
}

void UAcActionBarDomain::RefreshSpellTip(const UAcMagicModel* Magic)
{
	using EWay = UAcActionBarWidget::ESpellbookWay;
	const bool bPad = AcShellGamepad::IsLeading();
	ActionBarWidget->SetSpellTip(Magic && Magic->IsValid() && !Magic->GetSpellbookOrder().IsEmpty() &&
		!AcHudVisibility::IsOriginalViewPresented(ActionBarWidget->GetWorld()), bPad ? SpellbookPadLabel : SpellbookKeyLabel,
		!bPad ? EWay::Key : bSpellbookOnPadWheel ? EWay::PadWheel : EWay::PadButton);
}

void UAcActionBarDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	// #3698: the input layer runs a key's mode-specific bindings in the character's combat mode (Peace out of world).
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		const UAcUiModel* CombatModel = Subsystem->GetUiModel();
		const FAcUiActionBarState* Bar = CombatModel ? &CombatModel->GetActionBar() : nullptr;
		Input->SetCombatMode(Ctx.bInWorld && Bar != nullptr && Bar->bValid
			? AcInputActionCatalog::CombatModeFromRetail(static_cast<uint32>(Bar->CombatMode))
			: EAcInputCombatModes::Peace);
	}
	// ADR 0035 P1: an edit in flight settles (or times out) whether or not the bar shows.
	TickFavoriteEdit(FPlatformTime::Seconds());
	// #3209: the endowment's next queued request, once the bridge took the last.
	FlushEndowmentRequests();
	if (SpellBarWindows != nullptr)
	{
		// #2590: the split spell bar's next step (a tab switch, then the cast or edit it was for) once that settled.
		SpellBarWindows->TickDispatch(FPlatformTime::Seconds());
	}
	RepairIconCatalogEpoch(RenditionSubsystem
		? static_cast<uint64>(RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch) : 1);
	if (CVarActionBar.GetValueOnGameThread() == 0)
	{
		TeardownActionBar();
		return;
	}
	if (!Ctx.bInWorld)
	{
		return;
	}
	EnsureActionBar();
	if (ActionBarWidget == nullptr)
	{
		return;
	}
	RefreshHotkeyLabels();
	if (ShouldRunDeferredIconRefresh(
			bIconRefreshPendingAfterTransition,
			RenditionSubsystem && RenditionSubsystem->IsTransitionActive()))
	{
		bIconRefreshPendingAfterTransition = false;
		RefreshActionBarIcons();
	}
	// ADR 0033 P3 Interface Art: a runtime spell-icon build completes asynchronously on a worker,
	// so a slot that resolved to the cooked icon (or to nothing, in a base-only package) while the
	// build was pending would never upgrade. Poll the runtime spell-icon residency generation and
	// re-resolve when it advances, so the newly resident runtime texture reaches the UMG brush.
	if (UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr)
	{
		const uint64 SpellIconGeneration = Assets->GetRuntimeSpellIconResidencyGeneration();
		if (SpellIconGeneration != LastRuntimeSpellIconGeneration)
		{
			LastRuntimeSpellIconGeneration = SpellIconGeneration;
			RefreshActionBarIcons();
		}
	}
	if (PendingEndowmentIconDid != 0u)
	{
		// #3209: the caster's icon was still loading when the endowment's slot was drawn; redraw once it is there.
		UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
		if (Inventory == nullptr || Inventory->ResolveItemIcon(PendingEndowmentIconDid, true) != nullptr)
		{
			PendingEndowmentIconDid = 0u;
			RefreshActionBarIcons();
		}
	}
	RefreshSpellTip(Subsystem ? Subsystem->GetMagicModel() : nullptr);
	const FAcUiActionBarState* State = GetActionBarState();
	const bool bShowSpell = State != nullptr && State->bValid && State->bSpellsValid &&
		State->Presentation == EAcUiActionBarPresentation::Spell;
	const bool bShowCombat = State != nullptr && State->bValid && State->bCombatValid &&
		(State->Presentation == EAcUiActionBarPresentation::Melee ||
		 State->Presentation == EAcUiActionBarPresentation::Missile);
	ActionBarWidget->SetActionBarVisible(bShowSpell || bShowCombat);
	if (!bShowCombat && Subsystem != nullptr)
	{
		Subsystem->SetCombatAttackHeld(2, false); // retail MEDIUM; release ignores height
	}
	if (SpellBarWindows != nullptr)
	{
		// #2590: the split windows follow the character's mode and arrangement, and show only in magic stance.
		SpellBarWindows->TickWindows(bShowSpell);
	}
	// Shown for a gamepad to put spells on (#9506), it casts nothing.
	if (bShowSpell && State != PlacingBar.Get())
	{
		HandleShortcutKeys();
	}
	else if (bShowCombat)
	{
		HandleCombatKeys(*State, Dt);
	}
}

void UAcActionBarDomain::HandleCombatKeys(const FAcUiActionBarState& Bar, float DeltaSeconds)
{
	UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr;
	if (Input == nullptr)
	{
		return;
	}
	Input->StepGamepadAttackPower(Bar.Combat.DesiredPower, DeltaSeconds);
	// #3698: retail's power / accuracy keys step the desired-power bar a sixth (re/offsets/combat-bar.md).
	const bool bIncrease = Input->ConsumeActionPressed(TEXT("combat.power_increase"));
	const bool bDecrease = !bIncrease && Input->ConsumeActionPressed(TEXT("combat.power_decrease"));
	if (bIncrease || bDecrease)
	{
		const float Step = bIncrease ? AcInputActionCatalog::CombatPowerKeyStep : -AcInputActionCatalog::CombatPowerKeyStep;
		RequestAttackPower(FMath::Clamp(Bar.Combat.DesiredPower + Step, 0.0f, 1.0f));
	}
}

void UAcActionBarDomain::RepairIconCatalogEpoch(uint64 CatalogEpoch)
{
	if (ObservedIconCatalogEpoch != CatalogEpoch)
	{
		ObservedIconCatalogEpoch = CatalogEpoch;
		FailedIconCatalogEpoch = CatalogEpoch;
		FailedIconCandidateIdentities.Reset();
	}
	uint64 Removed = 0;
	for (auto Iterator = PendingIconLoads.CreateIterator(); Iterator &&
		Removed < FMattekarRenditionLimits::EvictionEntriesPerTick; ++Iterator)
	{
		if (Iterator.Value().CatalogEpoch != CatalogEpoch)
		{
			Iterator.RemoveCurrent();
			++Removed;
		}
	}
	if (Removed > 0)
	{
		UE_LOG(LogAcUi, Display,
			TEXT("Action bar: released %llu stale rendition load(s) after catalog epoch %llu"),
			Removed, CatalogEpoch);
	}
}

void UAcActionBarDomain::OnBridgeLost()
{
	FavoriteEdit.Reset();
	PendingOp = 0u;
	PendingMoveSpellId = 0;
	PendingSelectTab = INDEX_NONE;
	QueuedSpellTab = INDEX_NONE;
	QueuedEndowmentRequests.Reset();
	TeardownActionBar();
}

bool UAcActionBarDomain::IsActionBarVisible() const
{
	return ActionBarWidget != nullptr &&
		ActionBarWidget->GetVisibility() != ESlateVisibility::Collapsed;
}

FString UAcActionBarDomain::GetResolvedActionBarClassPath() const
{
	return ResolvedActionBarClass ? ResolvedActionBarClass->GetPathName() : FString();
}

UTexture2D* UAcActionBarDomain::ResolveSpellIcon(uint32 IconId, bool bReversed, bool* bOutReversedFill)
{
	if (bOutReversedFill)
	{
		*bOutReversedFill = false;
	}
	UAcAssetLibrary* Assets =
		Subsystem != nullptr ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	const uint8 EffectiveRendition = GetRequestedInterfaceArtRendition();
	const bool bClassicEffective =
		EffectiveRendition == static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);

	// ADR 0033 P3: at Classic effective the runtime spell-icon texture (ACTX corpus keyed
	// by icon DID) is the primary source; the cooked soft-path plan below is the transient
	// and retained fallback. At a higher effective rendition (ADR 0027 P3 Restored slice)
	// the runtime corpus is Classic-only, so it must NOT short-circuit the rendition plan;
	// it becomes the honest requested-constrained fallback for an icon with no higher
	// provider and while a higher-rendition texture is still loading. Reversed or not, every spell takes
	// the same gates (#7821); the runtime texture says whether it carries retail's red fill.
	if (bClassicEffective && Assets != nullptr)
	{
		UTexture2D* Runtime = Assets->ResolveSpellIconTexture(IconId, bReversed, bOutReversedFill);
		// A Reversed icon still building waits for its red fill rather than show the plain cooked icon.
		if (Runtime || (bReversed && Assets->IsSpellIconRuntimeReady()))
		{
			return Runtime;
		}
	}
	FSoftObjectPath PlannedPath;
	FString PlannedIdentity;
	uint64 PlannedEpoch = 0;
	bool bCatalogCandidate = false;
	if (!BuildIconPlan(
			IconId, EffectiveRendition, 0, PlannedPath,
			PlannedIdentity, PlannedEpoch, bCatalogCandidate))
	{
		if (!bClassicEffective && Assets != nullptr)
		{
			return Assets->ResolveSpellIconTexture(IconId, bReversed, bOutReversedFill);
		}
		return nullptr;
	}
	if (TObjectPtr<UTexture2D>* Loaded = LoadedIcons.Find(IconId);
		Loaded && IsCurrentIconPlan(
			LoadedIconCandidateIdentities.FindRef(IconId),
			LoadedIconCatalogEpochs.FindRef(IconId), PlannedIdentity, PlannedEpoch))
	{
		return Loaded->Get();
	}
	const FAcActionBarPendingIconLoad* Pending = PendingIconLoads.Find(IconId);
	if (!Pending || Pending->CandidateIdentity != PlannedIdentity ||
		Pending->CatalogEpoch != PlannedEpoch)
	{
		if (!RenditionSubsystem || !RenditionSubsystem->IsTransitionActive())
		{
			BeginIconLoad(IconId, 0);
		}
		else
		{
			bIconRefreshPendingAfterTransition = true;
		}
	}
	// While a higher-rendition icon streams in, show the Classic runtime texture rather
	// than a blank slot; the resident higher-rendition texture replaces it once loaded.
	if (!bClassicEffective && Assets != nullptr)
	{
		return Assets->ResolveSpellIconTexture(IconId, bReversed, bOutReversedFill);
	}
	return nullptr;
}

UMaterialInterface* UAcActionBarDomain::ResolveSpellIconRim(UTexture2D& Icon, UTexture2D* Mark)
{
	UAcAssetLibrary* Assets = Subsystem != nullptr ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	// Retail's red fill (DidMapper 0x2500000B key 1) rides the item icon corpus, which carries the whole 0x06
	// namespace; null until it is resident, so the icon shows without the rim for that moment.
	UTexture2D* Fill = Assets != nullptr ? Assets->ResolveItemIconTexture(AcSpellIconArt::ReversedFillDid) : nullptr;
	UMaterialInterface* Master = Fill != nullptr ? AcInventoryHelpers::EffectRimMaterial() : nullptr;
	if (Master == nullptr)
	{
		return nullptr;
	}
	TObjectPtr<UMaterialInstanceDynamic>& Rim = SpellIconRimLookup.FindOrAdd({FObjectKey(&Icon), FObjectKey(Mark)});
	if (Rim == nullptr || Rim->Parent != Master)
	{
		Rim = UMaterialInstanceDynamic::Create(Master, this);
		if (Rim == nullptr)
		{
			return nullptr;
		}
		SpellIconRims.Add(Rim);
		Rim->SetTextureParameterValue(TEXT("BaseArt"), &Icon);
		if (Mark)
		{
			// The corner mark sits over the icon: the rim leaves out the art under it, so no red rings the mark.
			Rim->SetTextureParameterValue(TEXT("Mask"), Mark);
			Rim->SetScalarParameterValue(TEXT("UseMask"), 1.0f);
		}
		// Drawn ReversedRimScale times the icon's size, centred on it (FAcUiItemArt::EffectScale): the
		// material maps its quad back onto the icon, so the rim has room past the icon's edge.
		Rim->SetScalarParameterValue(TEXT("Expand"), AcSpellIconArt::ReversedRimScale);
		Rim->SetScalarParameterValue(TEXT("RimWidth"), AcSpellIconArt::ReversedRimWidth);
	}
	Rim->SetTextureParameterValue(TEXT("EffectColor"), Fill);
	return Rim;
}

UTexture2D* UAcActionBarDomain::ResolveSpellChrome(uint32 Did)
{
	FSoftObjectPath Path;
	FString Identity;
	uint64 Epoch = 0;
	bool bCatalogCandidate = false;
	if (Did != 0u && BuildIconPlan(Did, GetRequestedInterfaceArtRendition(), 0, Path, Identity, Epoch, bCatalogCandidate))
	{
		return ResolveSpellIcon(Did);
	}
	UAcAssetLibrary* Assets = Subsystem != nullptr ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	return Assets != nullptr ? Assets->ResolveSpellChromeTexture(Did) : nullptr;
}

FAcUiItemArt UAcActionBarDomain::SpellArt(int64 IconId, int32 ScarabLevel, int32 Bitfield)
{
	if (IconId <= 0 || IconId > 0xFFFFFFFFll)
	{
		return FAcUiItemArt();
	}
	return AcSpellIconArt::SpellArt(static_cast<uint32>(IconId), ScarabLevel, static_cast<uint32>(Bitfield),
		[this](uint32 Did, bool bReversed, bool& bOutReversedFill) { return ResolveSpellIcon(Did, bReversed, &bOutReversedFill); },
		[this](uint32 Did) { return ResolveSpellChrome(Did); },
		[this](UTexture2D& Icon, UTexture2D* Mark) { return ResolveSpellIconRim(Icon, Mark); });
}

FAcUiItemArt UAcActionBarDomain::EndowmentArt(const FAcUiSpellEndowment& Endowment)
{
	if (!Endowment.bPresent)
	{
		return FAcUiItemArt();
	}
	// Retail's endowment icon: the spell's icon under, the caster's own icon over it (UpdateEndowmentIcon).
	FAcUiItemArt Art = SpellArt(Endowment.Spell.IconId, Endowment.Spell.IconPowerLevel, Endowment.Spell.Bitfield);
	UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Items = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	if (Items != nullptr && Items->FindItem(Endowment.ItemIid, Item) && Item.BaseIconDid > 0 &&
		Item.BaseIconDid <= 0xFFFFFFFFll)
	{
		const uint32 IconDid = static_cast<uint32>(Item.BaseIconDid);
		Art.Overlay = Inventory->ResolveItemIcon(IconDid, true);
		PendingEndowmentIconDid = Art.Overlay == nullptr ? IconDid : 0u;
	}
	return Art;
}

FString UAcActionBarDomain::GetEndowmentItemName(int64 ItemIid) const
{
	const UAcInventoryDomain* Inventory = Subsystem ? Subsystem->GetDomain<UAcInventoryDomain>() : nullptr;
	const UAcUiInventoryModel* Items = Inventory ? Inventory->GetModel() : nullptr;
	FAcUiInventoryItem Item;
	return Items != nullptr && Items->FindItem(ItemIid, Item) ? Item.Name : FString();
}

bool UAcActionBarDomain::RequestAttackPower(float Power)
{
	return Subsystem != nullptr && Subsystem->RequestAttackPower(Power);
}

void UAcActionBarDomain::SetCombatAttackHeld(int32 Height, bool bHeld)
{
	if (Subsystem != nullptr)
	{
		Subsystem->SetCombatAttackHeld(Height, bHeld);
	}
}

void UAcActionBarDomain::EnsureActionBar()
{
	if (ActionBarWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	ActionBarWidget = CreateWidget<UAcActionBarWidget>(World, ResolveActionBarClass());
	if (ActionBarWidget != nullptr)
	{
		ActionBarWidget->SetActionBarDomain(this);
		UAcUiWindowManager::PresentIn(Subsystem, ActionBarWidget);
		// A new bar has no labels yet: the next relabel gives it them.
		LabelledInput.Reset();
	}
}

/** Key as a sentence names it: a key cap's "Pad A" and "Back" ("hold Back") read badly there. Empty for no key. */
static FText NamePadButton(const FKey& Key)
{
	FAcInputChord Chord;
	Chord.Key = Key;
	return !Chord.IsValid() ? FText::GetEmpty()
		: Key == EKeys::Gamepad_Special_Left ? NSLOCTEXT("MattekarActionBar", "PadView", "View")
		: Key == EKeys::Gamepad_FaceButton_Bottom ? NSLOCTEXT("MattekarActionBar", "PadA", "A")
		: Key == EKeys::Gamepad_FaceButton_Right ? NSLOCTEXT("MattekarActionBar", "PadB", "B")
		: Key == EKeys::Gamepad_FaceButton_Left ? NSLOCTEXT("MattekarActionBar", "PadX", "X")
		: Key == EKeys::Gamepad_FaceButton_Top ? NSLOCTEXT("MattekarActionBar", "PadY", "Y")
		: FText::FromString(Chord.ToShortDisplayString());
}

void UAcActionBarDomain::RefreshHotkeyLabels()
{
	const UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : TestInput.Get();
	const uint64 Generation = Input ? Input->GetCommittedBindingsGeneration() : 0u;
	if (!ActionBarWidget || !Input || (LabelledInput.Get() == Input && LabelledGeneration == Generation))
	{
		return;
	}
	LabelledInput = Input;
	LabelledGeneration = Generation;
	// P4-3 (#2216): each slot shows the key bound to action_bar.<n>; a later slot, or an unbound one, none.
	ActionBarKeyLabels.Reset();
	for (int32 Number = 1; Number <= 9; ++Number)
	{
		ActionBarKeyLabels.Add(Input->GetSlotHotkeyLabel(TEXT("action_bar"), Number));
	}
	// #2590 PR6: the slot keys, spell_bar.<tab>.<slot> (blank while unbound).
	SlotKeyLabels.Reset();
	for (int32 Tab = 0; Tab < AcInputActionCatalog::SpellBarSlotKeyTabs; ++Tab)
	{
		for (int32 Slot = 0; Slot < AcInputActionCatalog::SpellBarSlotKeysPerTab; ++Slot)
		{
			SlotKeyLabels.Add(Input->GetSlotKeyLabel(AcInputActionCatalog::SpellBarSlotKeyId(Tab, Slot)));
		}
	}
	// #2412: the tab arrows name the keys that do the same, following a rebind; PR6: the spell arrows too.
	PreviousTabKeyLabel = FText::FromString(Input->GetCommittedActionDisplayString(TEXT("spell_tab.previous")));
	NextTabKeyLabel = FText::FromString(Input->GetCommittedActionDisplayString(TEXT("spell_tab.next")));
	PreviousSpellKeyLabel = FText::FromString(Input->GetCommittedActionDisplayString(TEXT("spell.select_previous")));
	NextSpellKeyLabel = FText::FromString(Input->GetCommittedActionDisplayString(TEXT("spell.select_next")));
	SpellbookKeyLabel = FText::FromString(Input->GetCommittedActionDisplayString(TEXT("ui.magic")));
	const FKey PadButton = Input->FindGamepadKey(TEXT("ui.magic"));
	bSpellbookOnPadWheel = !PadButton.IsValid();
	SpellbookPadLabel = NamePadButton(bSpellbookOnPadWheel ? Input->FindGamepadKey(TEXT("gamepad.windows")) : PadButton);
	ApplyKeyLabels(*ActionBarWidget);
	if (SpellBarWindows != nullptr)
	{
		SpellBarWindows->RefreshKeyLabels();
	}
}

void UAcActionBarDomain::ApplyKeyLabels(UAcActionBarWidget& Widget) const
{
	Widget.SetHotkeyLabels(ActionBarKeyLabels);
	Widget.SetSlotKeyLabels(SlotKeyLabels);
	Widget.SetTabStepKeyLabels(PreviousTabKeyLabel, NextTabKeyLabel);
	Widget.SetSpellStepKeyLabels(PreviousSpellKeyLabel, NextSpellKeyLabel);
}

TSubclassOf<UAcActionBarWidget> UAcActionBarDomain::ResolveActionBarClass()
{
	if (bActionBarClassResolved)
	{
		return ResolvedActionBarClass;
	}
	bActionBarClassResolved = true;
	ResolvedActionBarClass = UAcActionBarWidget::StaticClass();
	if (!ActionBarWidgetClass.IsNull())
	{
		if (UClass* LoadedClass = ActionBarWidgetClass.LoadSynchronous();
			LoadedClass != nullptr && LoadedClass->IsChildOf(UAcActionBarWidget::StaticClass()))
		{
			ResolvedActionBarClass = LoadedClass;
		}
	}
	return ResolvedActionBarClass;
}

void UAcActionBarDomain::TeardownActionBar()
{
	if (SpellBarWindows != nullptr)
	{
		SpellBarWindows->Teardown();
	}
	if (ActionBarWidget != nullptr)
	{
		// Release a held retail height request while the widget can still route through
		// this domain. Clearing the domain first would strand AC_IN_ATTACK until stale.
		ActionBarWidget->SetActionBarVisible(false);
		ActionBarWidget->RemoveFromParent();
		ActionBarWidget->SetActionBarDomain(nullptr);
		ActionBarWidget = nullptr;
	}
}

bool UAcActionBarDomain::BuildIconPlan(
	uint32 IconId,
	uint8 RequestedRendition,
	int32 AttemptIndex,
	FSoftObjectPath& OutPath,
	FString& OutCandidateIdentity,
	uint64& OutCatalogEpoch,
	bool& bOutCatalogCandidate)
{
	OutPath.Reset();
	OutCandidateIdentity.Reset();
	OutCatalogEpoch = 0;
	bOutCatalogCandidate = false;
	if (AttemptIndex == 0 && RenditionSubsystem && RequestedRendition <=
		static_cast<uint8>(EMattekarRenditionChoiceV1::Remastered))
	{
		FMattekarRenditionAssetResolution Resolution;
		if (RenditionSubsystem->ResolveAcPortalIcon(
				IconId, EMattekarRenditionIconUsage::Spell,
				static_cast<EMattekarRenditionChoiceV1>(RequestedRendition), Resolution) &&
			Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Classic)
		{
			// This Local identity names an ACTX record, not a cooked UObject. The
			// ordinary runtime resolver handles async completion and Classic fallback.
			if (UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, IconId, 1)) { return false; }
			if (FailedIconCatalogEpoch != Resolution.CatalogEpoch)
			{
				FailedIconCatalogEpoch = Resolution.CatalogEpoch;
				FailedIconCandidateIdentities.Reset();
			}
			if (FailedIconCandidateIdentities.FindRef(IconId) !=
				Resolution.ProviderCandidateId)
			{
				OutPath = FSoftObjectPath(Resolution.ObjectPath);
				OutCandidateIdentity = Resolution.ProviderCandidateId;
				OutCatalogEpoch = Resolution.CatalogEpoch;
				bOutCatalogCandidate = true;
				return OutPath.IsValid();
			}
		}
	}
	return false;
}

uint8 UAcActionBarDomain::GetRequestedInterfaceArtRendition() const
{
	// Interface Art is a per-target family: the coordinator pins its GLOBAL effective
	// rendition to Classic (only Environment/Water are elevated globally), and per-icon
	// resolution is instead driven by the player's REQUESTED rendition, with the
	// resolver's downward walk (ResolveAcPortalIcon) doing per-target fallback. Reading
	// the global effective here would force every icon Classic (ADR 0027 P3 Restored icons).
	if (!RenditionSubsystem)
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	const FMattekarRenditionStatusSnapshot& Status =
		RenditionSubsystem->GetStatusSnapshotRef();
	for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
	{
		if (Family.Family == EMattekarRenditionFamily::InterfaceArt)
		{
			return static_cast<uint8>(Family.Requested);
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

void UAcActionBarDomain::RecordFailedCatalogCandidate(
	uint32 IconId,
	const FString& CandidateIdentity,
	uint64 CatalogEpoch)
{
	if (FailedIconCatalogEpoch != CatalogEpoch)
	{
		FailedIconCatalogEpoch = CatalogEpoch;
		FailedIconCandidateIdentities.Reset();
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.NegativeEntries = FailedIconCandidateIdentities.Num();
	FMattekarRenditionCacheUsage Addition;
	Addition.NegativeEntries = FailedIconCandidateIdentities.Contains(IconId) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) ==
		EMattekarRenditionCachePressure::NegativeEntryLimit)
	{
		auto Iterator = FailedIconCandidateIdentities.CreateIterator();
		if (Iterator)
		{
			Iterator.RemoveCurrent();
			UE_LOG(LogAcUi, Display,
				TEXT("Action bar: evicted one negative rendition entry under cache pressure"));
		}
	}
	FailedIconCandidateIdentities.Add(IconId, CandidateIdentity);
}

void UAcActionBarDomain::BeginIconLoad(uint32 IconId, int32 AttemptIndex)
{
	if (!IconStreamableManager)
	{
		return;
	}
	FSoftObjectPath Path;
	FString CandidateIdentity;
	uint64 CatalogEpoch = 0;
	bool bCatalogCandidate = false;
	if (!BuildIconPlan(
			IconId, GetRequestedInterfaceArtRendition(), AttemptIndex, Path,
			CandidateIdentity, CatalogEpoch, bCatalogCandidate))
	{
		return;
	}
	if (const FAcActionBarPendingIconLoad* Existing = PendingIconLoads.Find(IconId);
		Existing && Existing->CandidateIdentity == CandidateIdentity &&
		Existing->CatalogEpoch == CatalogEpoch)
	{
		return;
	}
	FMattekarRenditionCacheUsage Usage;
	Usage.PendingLoads = PendingIconLoads.Num();
	FMattekarRenditionCacheUsage Addition;
	Addition.PendingLoads = PendingIconLoads.Contains(IconId) ? 0 : 1;
	if (FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition) !=
		EMattekarRenditionCachePressure::None)
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Action bar: rendition pending-load budget reached; icon 0x%08X deferred"),
			IconId);
		return;
	}
	FAcActionBarPendingIconLoad Pending;
	Pending.CandidateIdentity = CandidateIdentity;
	Pending.CatalogEpoch = CatalogEpoch;
	Pending.AttemptIndex = AttemptIndex;
	Pending.Handle = IconStreamableManager->RequestAsyncLoad(
		Path, FStreamableDelegate::CreateUObject(
			this, &UAcActionBarDomain::HandleIconLoaded,
			IconId, CandidateIdentity, CatalogEpoch, AttemptIndex));
	if (Pending.Handle.IsValid())
	{
		PendingIconLoads.Add(IconId, MoveTemp(Pending));
	}
}

void UAcActionBarDomain::HandleIconLoaded(
	uint32 IconId,
	FString CandidateIdentity,
	uint64 CatalogEpoch,
	int32 AttemptIndex)
{
	const FAcActionBarPendingIconLoad* CurrentPending = PendingIconLoads.Find(IconId);
	if (!CurrentPending || CurrentPending->CandidateIdentity != CandidateIdentity ||
		CurrentPending->CatalogEpoch != CatalogEpoch ||
		CurrentPending->AttemptIndex != AttemptIndex)
	{
		return;
	}
	FAcActionBarPendingIconLoad Pending;
	PendingIconLoads.RemoveAndCopyValue(IconId, Pending);
	UTexture2D* Texture = Pending.Handle.IsValid()
		? Cast<UTexture2D>(Pending.Handle->GetLoadedAsset()) : nullptr;
	const bool bTransitionActive =
		RenditionSubsystem && RenditionSubsystem->IsTransitionActive();
	if (bTransitionActive)
	{
		bIconRefreshPendingAfterTransition = true;
		return;
	}
	if (!Texture && AttemptIndex == 0)
	{
		RecordFailedCatalogCandidate(IconId, CandidateIdentity, CatalogEpoch);
		UE_LOG(LogAcUi, Warning,
			TEXT("Action bar: authored rendition candidate %s failed for spell icon 0x%08X; "
				 "the runtime Classic texture remains authoritative"),
			*CandidateIdentity, IconId);
		return;
	}
	FSoftObjectPath CurrentPath;
	FString CurrentIdentity;
	uint64 CurrentEpoch = 0;
	bool bCurrentCatalogCandidate = false;
	if (!BuildIconPlan(
			IconId, GetRequestedInterfaceArtRendition(), 0, CurrentPath,
			CurrentIdentity, CurrentEpoch, bCurrentCatalogCandidate) ||
		!ShouldAcceptDirectIconCompletion(bTransitionActive, CandidateIdentity, CatalogEpoch,
			CurrentIdentity, CurrentEpoch))
	{
		return;
	}
	if (Texture)
	{
		FMattekarRenditionCacheUsage Usage;
		Usage.Entries = LoadedIcons.Num() - (LoadedIcons.Contains(IconId) ? 1 : 0);
		for (const TPair<uint32, TObjectPtr<UTexture2D>>& Entry : LoadedIcons)
		{
			if (Entry.Key != IconId)
			{
				Usage.StrongReferenceBytes +=
					FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Entry.Value);
			}
		}
		FMattekarRenditionCacheUsage Addition;
		Addition.Entries = 1;
		Addition.StrongReferenceBytes =
			FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Texture);
		const EMattekarRenditionCachePressure Pressure =
			FMattekarRenditionCachePolicy::CheckAdmission(Usage, Addition);
		if (Pressure != EMattekarRenditionCachePressure::None)
		{
			UE_LOG(LogAcUi, Warning,
				TEXT("Action bar: rejected spell icon 0x%08X under rendition cache pressure %u"),
				IconId, static_cast<uint8>(Pressure));
			if (AttemptIndex == 0)
			{
				RecordFailedCatalogCandidate(IconId, CandidateIdentity, CatalogEpoch);
			}
			return;
		}
		LoadedIcons.Add(IconId, Texture);
		LoadedIconCandidateIdentities.Add(IconId, CandidateIdentity);
		LoadedIconCatalogEpochs.Add(IconId, CatalogEpoch);
		++SpellIconLoadGeneration;
		UE_LOG(LogAcUi, Display,
			TEXT("Action bar: committed spell icon 0x%08X candidate=%s epoch=%llu"),
			IconId, *CandidateIdentity, CatalogEpoch);
		RefreshActionBarIcons();
	}
}

void UAcActionBarDomain::RegisterRenditionParticipant()
{
	if (!RenditionSubsystem || RenditionParticipant.IsValid())
	{
		return;
	}
	TSharedRef<FAcActionBarRenditionParticipant> Participant =
		MakeShared<FAcActionBarRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcUi, Error,
			TEXT("Action bar: rendition participant registration failed: %s"), *Error);
		return;
	}
	RenditionParticipant = Participant;
}

void UAcActionBarDomain::UnregisterRenditionParticipant()
{
	if (!RenditionSubsystem || !RenditionParticipant.IsValid())
	{
		return;
	}
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
			RenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("Action bar: rendition participant unregister failed: %s"), *Error);
	}
	RenditionParticipant.Reset();
}

void UAcActionBarDomain::RefreshActionBarIcons()
{
	if (ActionBarWidget)
	{
		ActionBarWidget->RefreshSpellIcons();
	}
	if (SpellBarWindows != nullptr)
	{
		SpellBarWindows->RefreshSpellIcons();
	}
}

void UAcActionBarDomain::HandleShortcutKeys()
{
	if (Subsystem == nullptr || ActionBarWidget == nullptr)
	{
		return;
	}
	UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input == nullptr)
	{
		return;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetKeyboardFocusedWidget() : nullptr;
	const bool bAllowPlayerInput = !Focused || !Focused->GetTypeAsString().Contains(TEXT("EditableText"));
	const auto ConsumeShortcut = [Input, bAllowPlayerInput](FName Action)
	{
		return Input->ConsumeActionPressed(Action, nullptr, bAllowPlayerInput);
	};
	for (int32 Index = 0; Index < 9; ++Index)
	{
		if (ConsumeShortcut(FName(*FString::Printf(TEXT("action_bar.%d"), Index + 1))))
		{
			// #2590 PR5: the key's cell (in the split view a gap casts nothing).
			ActionBarWidget->CastKeySlot(Index);
			return;
		}
	}
	// #2227: retail's spell-tab keys (ClientCombatSystem::HandleMagicAction), only while the spell bar
	// shows, as retail runs them only in magic stance. The target comes from the open tab in the snapshot.
	struct FSpellTabKey
	{
		const TCHAR* ActionId;
		EAcSpellTabStep Step;
	};
	static const FSpellTabKey TabKeys[] = {
		{TEXT("spell_tab.previous"), EAcSpellTabStep::Previous},
		{TEXT("spell_tab.next"), EAcSpellTabStep::Next},
		{TEXT("spell_tab.first"), EAcSpellTabStep::First},
		{TEXT("spell_tab.last"), EAcSpellTabStep::Last},
	};
	for (const FSpellTabKey& Key : TabKeys)
	{
		if (ConsumeShortcut(Key.ActionId))
		{
			StepSpellTab(Key.Step);
			return;
		}
	}
	// #2590 PR6: the slot keys cast the spell in their tab's slot; retail's spell-selection keys act on the window last
	// used (the spell bar in Single mode).
	for (int32 Tab = 0; Tab < AcInputActionCatalog::SpellBarSlotKeyTabs; ++Tab)
	{
		for (int32 Slot = 0; Slot < AcInputActionCatalog::SpellBarSlotKeysPerTab; ++Slot)
		{
			if (ConsumeShortcut(AcInputActionCatalog::SpellBarSlotKeyId(Tab, Slot)))
			{
				CastSpellBarSlotKey(Tab, Slot);
				return;
			}
		}
	}
	if (ConsumeShortcut(TEXT("spell.select_previous")))
	{
		StepSpellSelectionByKey(false);
		return;
	}
	if (ConsumeShortcut(TEXT("spell.select_next")))
	{
		StepSpellSelectionByKey(true);
		return;
	}
	// #3698: retail's CombatFirstSpell / CombatLastSpell, on the same window.
	if (ConsumeShortcut(TEXT("spell.select_first")))
	{
		SelectEndSpellByKey(false);
		return;
	}
	if (ConsumeShortcut(TEXT("spell.select_last")))
	{
		SelectEndSpellByKey(true);
		return;
	}
	if (ConsumeShortcut(TEXT("spell.cast_selected")))
	{
		CastSelectedSpellByKey();
	}
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcActionBarRenditionOwnerPolicyTest,
	"Mattekar.Rendition.P2.ActionBarOwnerPolicy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarRenditionOwnerPolicyTest::RunTest(const FString&)
{
	TestTrue(TEXT("matching candidate/epoch cache entry is current"),
		IsCurrentIconPlan(TEXT("candidate-a"), 7, TEXT("candidate-a"), 7));
	TestFalse(TEXT("catalog epoch invalidates a cached icon"),
		IsCurrentIconPlan(TEXT("candidate-a"), 7, TEXT("candidate-a"), 8));
	TestFalse(TEXT("candidate identity invalidates a cached icon"),
		IsCurrentIconPlan(TEXT("candidate-a"), 7, TEXT("candidate-b"), 7));
	TestFalse(TEXT("ordinary completion cannot commit during a transition"),
		ShouldAcceptDirectIconCompletion(
			true, TEXT("candidate-a"), 7, TEXT("candidate-a"), 7));
	TestFalse(TEXT("stale ordinary completion cannot commit after a plan change"),
		ShouldAcceptDirectIconCompletion(
			false, TEXT("candidate-a"), 7, TEXT("candidate-b"), 8));
	TestTrue(TEXT("current ordinary completion commits when no transition is active"),
		ShouldAcceptDirectIconCompletion(
			false, TEXT("candidate-a"), 7, TEXT("candidate-a"), 7));
	TestTrue(TEXT("active transaction completion may stage"),
		IsCurrentPrepareCompletion(11, 11, true, 11));
	TestFalse(TEXT("superseded transaction completion is owner-locally stale"),
		IsCurrentPrepareCompletion(10, 11, true, 11));
	TestFalse(TEXT("aborted transaction completion is owner-locally stale"),
		IsCurrentPrepareCompletion(11, 11, false, 0));
	TestFalse(TEXT("deferred refresh waits for the transition fence"),
		ShouldRunDeferredIconRefresh(true, true));
	TestTrue(TEXT("deferred refresh runs after the transition fence"),
		ShouldRunDeferredIconRefresh(true, false));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAcActionBarRenditionParticipantStateTest,
	"Mattekar.Rendition.P2.ActionBarParticipantState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcActionBarRenditionParticipantStateTest::RunTest(const FString&)
{
	TStrongObjectPtr<UAcActionBarDomain> Domain(NewObject<UAcActionBarDomain>());
	Domain->IconStreamableManager = MakePimpl<FStreamableManager>();
	FAcActionBarPendingIconLoad StalePending;
	StalePending.CandidateIdentity = TEXT("stale-provider");
	StalePending.CatalogEpoch = 3;
	Domain->PendingIconLoads.Add(1, MoveTemp(StalePending));
	FAcActionBarPendingIconLoad CurrentPending;
	CurrentPending.CandidateIdentity = TEXT("current-provider");
	CurrentPending.CatalogEpoch = 4;
	Domain->PendingIconLoads.Add(2, MoveTemp(CurrentPending));
	Domain->FailedIconCatalogEpoch = 3;
	Domain->FailedIconCandidateIdentities.Add(1, TEXT("stale-provider"));
	Domain->RepairIconCatalogEpoch(4);
	TestFalse(TEXT("catalog repair releases an unrequested stale icon load"),
		Domain->PendingIconLoads.Contains(1));
	TestTrue(TEXT("catalog repair retains a current icon load"),
		Domain->PendingIconLoads.Contains(2));
	TestTrue(TEXT("catalog repair clears epoch-specific icon negatives"),
		Domain->FailedIconCandidateIdentities.IsEmpty());
	TSharedRef<FAcActionBarRenditionParticipant> Participant =
		MakeShared<FAcActionBarRenditionParticipant>(*Domain.Get());

	FMattekarRenditionPrepareContext First;
	First.TransactionToken = 21;
	First.AttemptIndex = 0;
	TSharedPtr<const FMattekarRenditionPreparedHandle> FirstHandle;
	bool bFirstFailed = false;
	Participant->Prepare(
		First,
		[&FirstHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			FirstHandle = MoveTemp(Handle);
		},
		[&bFirstFailed](FName) { bFirstFailed = true; });
	TestFalse(TEXT("empty resident prepare does not fail"), bFirstFailed);
	TestTrue(TEXT("empty resident prepare produces a handle"), FirstHandle.IsValid());
	TestTrue(TEXT("prepared payload is retained until commit"),
		Participant->Prepared.Contains(First.TransactionToken));
	TestTrue(TEXT("completed empty operation releases its operation entry"),
		Participant->Operations.IsEmpty());
	if (!FirstHandle.IsValid())
	{
		return false;
	}
	Participant->Commit(First, *FirstHandle);
	TestFalse(TEXT("commit releases the prepared payload"),
		Participant->Prepared.Contains(First.TransactionToken));

	const uint64 SupersededToken = 31;
	const uint64 SupersededKey = SupersededToken << 8;
	Participant->Operations.Add(
		SupersededKey, MakeShared<FAcActionBarLoadOperation>());
	Participant->Prepared.Add(SupersededToken, FAcPreparedActionBarIcons{});
	FMattekarRenditionPrepareContext Replacement;
	Replacement.TransactionToken = 32;
	TSharedPtr<const FMattekarRenditionPreparedHandle> ReplacementHandle;
	Participant->Prepare(
		Replacement,
		[&ReplacementHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			ReplacementHandle = MoveTemp(Handle);
		},
		[](FName) {});
	TestTrue(TEXT("replacement prepare produces a handle"), ReplacementHandle.IsValid());
	TestFalse(TEXT("replacement prepare releases a superseded operation"),
		Participant->Operations.Contains(SupersededKey));
	TestFalse(TEXT("replacement prepare releases a superseded prepared payload"),
		Participant->Prepared.Contains(SupersededToken));

	const uint64 StaleToken = 41;
	const uint64 StaleKey = StaleToken << 8;
	Participant->bUseTestTransitionState = true;
	Participant->bTestTransitionActive = true;
	Participant->TestTransitionStatus.TransactionToken = 42;
	Participant->TestTransitionStatus.AttemptIndex = 0;
	Participant->Operations.Add(StaleKey, MakeShared<FAcActionBarLoadOperation>());
	Participant->LatestOperationKey = 42 << 8;
	bool bStaleReady = false;
	Participant->CompletePrepare(
		StaleKey,
		StaleToken,
		[&bStaleReady](TSharedPtr<const FMattekarRenditionPreparedHandle>)
		{
			bStaleReady = true;
		},
		[](FName) {});
	TestTrue(TEXT("stale completion reports terminal readiness"), bStaleReady);
	TestFalse(TEXT("stale completion releases its operation"),
		Participant->Operations.Contains(StaleKey));
	TestFalse(TEXT("stale completion never retains a prepared payload"),
		Participant->Prepared.Contains(StaleToken));
	const uint64 ActiveToken = 42;
	const uint64 ActiveKey = ActiveToken << 8;
	Participant->Operations.Add(ActiveKey, MakeShared<FAcActionBarLoadOperation>());
	Participant->LatestOperationKey = ActiveKey;
	TSharedPtr<const FMattekarRenditionPreparedHandle> ActiveHandle;
	Participant->CompletePrepare(
		ActiveKey,
		ActiveToken,
		[&ActiveHandle](TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
		{
			ActiveHandle = MoveTemp(Handle);
		},
		[](FName) {});
	TestTrue(TEXT("active completion produces a prepared handle"), ActiveHandle.IsValid());
	TestTrue(TEXT("active completion retains its staged payload"),
		Participant->Prepared.Contains(ActiveToken));
	FMattekarRenditionPrepareContext Active;
	Active.TransactionToken = ActiveToken;
	bool bActiveAbortAcknowledged = false;
	Participant->Abort(
		Active,
		ActiveHandle,
		[&bActiveAbortAcknowledged]() { bActiveAbortAcknowledged = true; });
	TestTrue(TEXT("active payload abort acknowledges cleanup"), bActiveAbortAcknowledged);
	TestFalse(TEXT("active payload abort releases staged state"),
		Participant->Prepared.Contains(ActiveToken));

	bool bAbortAcknowledged = false;
	Participant->Abort(
		Replacement,
		ReplacementHandle,
		[&bAbortAcknowledged]() { bAbortAcknowledged = true; });
	TestTrue(TEXT("abort acknowledges after owner-local cleanup"), bAbortAcknowledged);
	TestFalse(TEXT("abort releases the replacement payload"),
		Participant->Prepared.Contains(Replacement.TransactionToken));
	return true;
}

#endif
