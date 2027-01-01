// ============================================================================
// Inventory domain lifecycle and authoritative snapshot coordination (issue #525)
// ============================================================================

#include "AcInventoryDomain.h"
#include "AcEntryWidgetBuilds.h"
#include "AcNativeCommerceCommands.h"

#include "AcNotificationsDomain.h"
#include "AcRetailUiDomain.h"
#include "AcBridgeLog.h"
#include "AcUiWindowManager.h"
#include "AcBridgeInput.h"
#include "AcNativeSessionTypes.h"
#include "AcBridgeReader.h"
#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeInputWriter.h"
#include "AcFrameContext.h" // Own the FAcFrameContextV2 definition used below.
#include "AcInventory.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidget.h"
#include "AcInventoryLootPolicy.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcPaperDollPortraitDomain.h"
#include "AcTargetedUseDomain.h"
#include "AcUiInventoryModel.h"
#include "AcWorldTooltipDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

static constexpr uint32 InventoryLayoutId = 0x21000023u;

static TAutoConsoleVariable<int32> CVarInventory(
	TEXT("ac.Inventory"), 1,
	TEXT("Enable the native inventory window. It starts hidden and B toggles it; 0 disables it."),
	ECVF_Default);

static TArray<FAcUiVendorItem> CopyUiVendorItems(
	const TArray<FAcVendorItemState>& SourceItems)
{
	TArray<FAcUiVendorItem> Items;
	Items.Reserve(SourceItems.Num());
	for (const FAcVendorItemState& Source : SourceItems)
	{
		FAcUiVendorItem& Item = Items.AddDefaulted_GetRef();
		Item.Iid = static_cast<int64>(Source.Iid);
		Item.Wcid = static_cast<int64>(Source.Wcid);
		Item.Ordinal = static_cast<int32>(Source.StockOrdinal);
		Item.Flags = static_cast<int64>(Source.Flags);
		Item.Quantity = static_cast<int64>(Source.Quantity);
		Item.MaximumQuantity = static_cast<int64>(Source.MaximumQuantity);
		Item.UnitPrice = static_cast<int64>(Source.UnitPrice);
		Item.UnitValue = static_cast<int64>(Source.UnitValue);
		Item.TotalPrice = static_cast<int64>(Source.TotalPrice);
		Item.CurrencyWcid = static_cast<int64>(Source.CurrencyWcid);
		Item.BaseIconDid = static_cast<int64>(Source.BaseIconDid);
		Item.UnderlayIconDid = static_cast<int64>(Source.UnderlayIconDid);
		Item.OverlayIconDid = static_cast<int64>(Source.OverlayIconDid);
		Item.ItemType = static_cast<int64>(Source.ItemType);
		Item.MetadataFlags = static_cast<int64>(Source.MetadataFlags);
		Item.ClientFlags = static_cast<int64>(Source.ClientFlags);
		Item.UiEffects = static_cast<int64>(Source.UiEffects);
		Item.Name = Source.Name;
	}
	return Items;
}

void UAcInventoryDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	Notifications = Owner.GetDomain<UAcNotificationsDomain>();
	if (UAcBridgeInput* Input = Owner.GetInputSource())
	{
		Input->SetWorldDragStarter(FAcWorldDragStarter::CreateUObject(this, &UAcInventoryDomain::StartWorldObjectDrag));
	}
	if (UAcUiWindowManager* WindowManager = Owner.GetDomain<UAcUiWindowManager>())
	{
		RegisterWindowHooks(*WindowManager);
		BindLayoutWindowManager(WindowManager);
	}
	Model = NewObject<UAcUiInventoryModel>(this);
	Model->SetActionOwner(this);
	UiModel = Owner.GetUiModel();
	if (UiModel != nullptr)
	{
		UiModel->OnAppraisal.AddUniqueDynamic(this, &UAcInventoryDomain::HandleAppraisal);
		UiModel->OnCombatHit.AddUniqueDynamic(this, &UAcInventoryDomain::HandleCombatHit);
	}
	ResolvedInventoryClass = nullptr;
	bInventoryClassResolved = false;
	IconPaths.Reset();
	LoadedIcons.Reset();
	PendingIconLoads.Reset();
	IconStreamableManager = MakePimpl<FStreamableManager>();
	LoggedMissingIcons.Reset();
	RequiredIconLoads.Reset();
	FailedIconLoads.Reset();
	PendingDetailIid = 0;
	PendingDetailEpoch = 0u;
	PendingDetailDeadline = 0.0;
	PendingDetailRequestedAt = 0.0;
	bPendingDetailAwaitingSend = false;
	BackgroundAppraisalQueuedPlatformSeconds = 0.0;
	LastInventorySeq = ~0u;
	LastInventoryBurden = {};
	LastExternalSeq = ~0u;
	LastVendorSeq = ~0u;
	LastPresentedExternalSession = 0u;
	LastExternalBridgeEpoch = 0u;
	LastExternalPlayerEpoch = 0u;
	LastExternalGeneration = 0u;
	LastExternalSessionGeneration = 0u;
	LastExternalRootIid = 0u;
	bLastExternalTerminal = false;
	LastVendorBridgeEpoch = 0u;
	LastVendorPlayerEpoch = 0u;
	LastVendorGeneration = 0u;
	LastVendorSessionGeneration = 0u;
	bLastVendorTerminal = false;
	LastResultSeq = 0u;
	LastResultFlags = 0u;
	NextRequestCounter = 1u;
	Compaction.Reset();
	BulkMove.Reset();
	LootAll.Reset();
	Vendor.Reset();
	VendorClose = {};
	VendorDrop = {};
	PresentationScope.Reset();
	LastPresentationScopeDiagnostic.Reset();
	PresentationScopeWriterPid = 0u;
	ActivePresentationPlayerGuid = 0u;
	NextPresentationScopeResolveSeconds = 0.0;
	bPreferencesWritable = false;
	bPresentationPreferencesLoadFailed = false;
	bPresentationSaveDeferred = false;
	ResetPresentationPreferencesToDefaults();
}

void UAcInventoryDomain::Deinitialize()
{
	if (UAcBridgeInput* Input = Subsystem != nullptr ? Subsystem->GetInputSource() : nullptr)
	{
		Input->SetWorldDragStarter(FAcWorldDragStarter());
	}
	BindLayoutWindowManager(nullptr);
	TeardownInventory();
	if (UiModel != nullptr)
	{
		UiModel->OnAppraisal.RemoveDynamic(this, &UAcInventoryDomain::HandleAppraisal);
		UiModel->OnCombatHit.RemoveDynamic(this, &UAcInventoryDomain::HandleCombatHit);
	}
	UiModel = nullptr;
	LoadedIcons.Reset();
	for (TPair<uint32, TSharedPtr<FStreamableHandle>>& Pair : PendingIconLoads)
	{
		if (Pair.Value.IsValid())
		{
			Pair.Value->CancelHandle();
		}
	}
	PendingIconLoads.Reset();
	IconStreamableManager.Reset();
	IconPaths.Reset();
	LoggedMissingIcons.Reset();
	RequiredIconLoads.Reset();
	FailedIconLoads.Reset();
	AwaitingBuildIcons.Reset();
	ResolvedInventoryClass = nullptr;
	bInventoryClassResolved = false;
	if (Model != nullptr)
	{
		Model->SetActionOwner(nullptr);
	}
	Model = nullptr;
	Subsystem = nullptr;
	LastItemCooldownsSeq = ~0u;
	ItemCooldowns = FAcItemCooldownsState();
	LootTiers.Reset();
	bLootTiersOn = false;
	LootTiersDetailRevision = 0;
	LootTiersMagicGeneration = -1;
	LootTiersMagicSpellCount = -1;
	LastInventorySeq = ~0u;
	LastExternalSeq = ~0u;
	LastVendorSeq = ~0u;
	LastPresentedExternalSession = 0u;
	LastExternalBridgeEpoch = 0u;
	LastExternalPlayerEpoch = 0u;
	LastExternalGeneration = 0u;
	LastExternalSessionGeneration = 0u;
	LastExternalRootIid = 0u;
	bLastExternalTerminal = false;
	LastVendorBridgeEpoch = 0u;
	LastVendorPlayerEpoch = 0u;
	LastVendorGeneration = 0u;
	LastVendorSessionGeneration = 0u;
	bLastVendorTerminal = false;
	LastResultSeq = 0u;
	LastResultFlags = 0u;
	NextRequestCounter = 1u;
	Compaction.ResetForDeinitialize();
	BulkMove.Reset();
	LootAll.ResetForDeinitialize();
	GamepadLoot = {};
	bCloseExternalAfterLootAll = false;
	DeferredCloseSession = 0;
	DeferredCloseDeadline = 0.0;
	VendorClose = {};
	VendorDrop = {};
	PendingDetailIid = 0;
	PendingDetailEpoch = 0u;
	PendingDetailDeadline = 0.0;
	PendingDetailRequestedAt = 0.0;
	bPendingDetailAwaitingSend = false;
	BackgroundAppraisal.Reset();
	BackgroundAppraisalQueuedPlatformSeconds = 0.0;
	BackgroundAppraisalEpoch = 0u;
	ActivePresentationPlayerGuid = 0u;
}

void UAcInventoryDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	(void)Dt;
	TickPresentationScope(Ctx);
	TickPlayerDeath(Ctx);
	TickInventoryLifecycle(Ctx);
	TickIconRefresh();
	if (RetailHoveredIid != 0)
	{
		// The hovered slot's item may have changed size under a still pointer.
		SyncRetailHoveredStack(false);
	}
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	FAcBridgeInputWriter* Writer = Subsystem && Subsystem->GetInputSource()
		? Subsystem->GetInputSource()->GetWriter() : nullptr;
	if (Reader == nullptr || Model == nullptr)
	{
		return;
	}
	if (PendingDetailIid != 0 && bPendingDetailAwaitingSend)
	{
		const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		double SentAt = 0.0;
		const EAcNativeAppraisalDispatch Dispatch = Lobby != nullptr && PendingDetailIid > 0 &&
			PendingDetailIid <= 0xFFFFFFFFll
			? Lobby->GetNativeAppraisalDispatch(static_cast<uint32>(PendingDetailIid), PendingDetailRequestedAt, SentAt)
			: EAcNativeAppraisalDispatch::None;
		if (Dispatch == EAcNativeAppraisalDispatch::Sent)
		{
			PendingDetailDeadline = SentAt + 10.0;
			bPendingDetailAwaitingSend = false;
		}
		else if (Dispatch == EAcNativeAppraisalDispatch::None)
		{
			PendingDetailDeadline = FPlatformTime::Seconds() + 10.0;
			bPendingDetailAwaitingSend = false;
		}
	}
	if (PendingDetailIid != 0 && !bPendingDetailAwaitingSend && FPlatformTime::Seconds() >= PendingDetailDeadline)
	{
		ClearPendingDetail(EAcUiInventoryDetailState::Failed,
			AC_UI_DETAIL_ERR_APPRAISAL_TIMEOUT);
	}
	TickOperationResults(Writer);
	if (UAcBridgeInput* Input = Subsystem ? Subsystem->GetInputSource() : nullptr)
	{
		FAcNativeInventoryResult NativeResult;
		if (Input->TakeNativeInventoryResult(NativeResult) &&
			NativeResult.RequestId == static_cast<uint64>(Model->GetPendingRequestId()))
		{
			FAcUiInventoryOperationResult Result;
			Result.RequestId = static_cast<int64>(NativeResult.RequestId);
			Result.Action = Model->GetPendingAction();
			Result.State = static_cast<int32>(NativeResult.State);
			Result.Error = static_cast<int32>(NativeResult.Error);
			Result.SourceIid = Model->GetPendingSourceIid();
			if (Result.Action == AC_INVENTORY_ACTION_GIVE ||
				Result.Action == AC_INVENTORY_ACTION_USE_SOURCE_ON_TARGET)
			{
				Result.TargetIid = Model->GetPendingTargetIid();
			}
			Result.NativeError = static_cast<int32>(NativeResult.ServerError);
			Result.Reason = MoveTemp(NativeResult.Reason);
			Result.ObservedVendorGeneration = NativeResult.VendorGeneration;
			if (NativeResult.Error != AC_INVENTORY_ERROR_NONE)
			{
				Result.Flags = AC_INVENTORY_RESULT_GAME_SCREEN_TEXT;
			}
			Model->AppendOperationResult(Result);
			HandleBulkMoveResult(Result);
			HandleCompactionResult(Result);
			HandleLootAllResult(Result);
			GamepadLoot.HandleResult(*this, Result);
			HandleGroundSplitResult(Result);
			HandleVendorSplitResult(Result);
			HandleVendorTransactionResult(Result);
			HandleVendorCloseResult(Result);
		}
	}
	TickOperationSubmission();
	TickExternalContainerSnapshot(Reader);
	TickVendorSnapshot(Reader);
	// ADR 0017 P9b1: read details BEFORE the inventory snapshot phase, whose early
	// return would otherwise strand appraisals -- appraising does not change the
	// inventory generation, so the details channel would look dead for a reason no
	// test could see. Mirrors the ordering the monolithic tick relied on.
	IngestItemDetails(Reader);
	// Before the inventory snapshot phase, whose early return would skip it on a tick with no inventory change.
	TickItemCooldowns(Reader);
	TickInventorySnapshot(Reader);
	RefreshNativeVendorStage();
	ApplyComponentRestocks();
	TickVendorFollowUp();
	// After both snapshot phases, so a close Loot All deferred binds the generations its last
	// Take left; before the background appraisal, which waits on it (IsInventoryWorkPending).
	GamepadLoot.Tick(*this);
	TickDeferredExternalClose();
	TickVendorClose();
	TickVendorDrop();
	TickBackgroundAppraisal(Writer, Ctx);
	// After the details came in this tick.
	TickLootTiers();
}

void UAcInventoryDomain::TickPresentationScope(const FAcFrameContextV2& Ctx)
{
	if (!Ctx.bInWorld || Ctx.PlayerGuid == 0u)
	{
		DeactivatePresentationPreferenceScope();
	}
	else
	{
		if (ActivePresentationPlayerGuid != Ctx.PlayerGuid)
		{
			DeactivatePresentationPreferenceScope();
			if (InventoryWidget != nullptr)
			{
				InventoryWidget->RefreshPresentationPreferences();
			}
			ActivePresentationPlayerGuid = Ctx.PlayerGuid;
			NextPresentationScopeResolveSeconds = 0.0;
		}
		RefreshPresentationPreferenceScope(
			FPlatformTime::Seconds(), ActivePresentationPlayerGuid);
	}
}

void UAcInventoryDomain::TickPlayerDeath(const FAcFrameContextV2& Ctx)
{
	if (!Ctx.bInWorld || VitalsPlayerGuid != Ctx.PlayerGuid)
	{
		VitalsPlayerGuid = Ctx.bInWorld ? Ctx.PlayerGuid : 0u;
		bPlayerWasAlive = false;
	}
	if (!Ctx.bInWorld || !UiModel)
	{
		return;
	}
	const FAcUiVitals& Vitals = UiModel->GetVitals();
	if (!Vitals.bValid || Vitals.PlayerIid != Ctx.PlayerGuid || Vitals.HealthMax <= 0)
	{
		return;
	}
	const bool bDied = bPlayerWasAlive && Vitals.HealthCurrent == 0;
	bPlayerWasAlive = Vitals.HealthCurrent > 0;
	if (bDied)
	{
		bMattekarInventoryOpen = false;
		bRetailInventoryOpen = false;
		if (InventoryWidget)
		{
			InventoryWidget->SetInventoryOpen(false);
		}
	}
}

void UAcInventoryDomain::TickInventoryLifecycle(const FAcFrameContextV2& Ctx)
{
	bInventoryWindowsWanted = CVarInventory.GetValueOnGameThread() != 0 && Ctx.bInWorld;
	if (CVarInventory.GetValueOnGameThread() == 0)
	{
		TeardownInventory();
	}
	else if (Ctx.bInWorld)
	{
		if (AcEntryWidgetBuilds::MayBuild(
				InventoryWidget == nullptr || ExternalContainerWidget == nullptr || VendorWidget == nullptr))
		{
			EnsureInventory(/*bOneWindow*/ true);
		}
		if (InventoryWidget)
		{
			const UAcLegacyViewDomain* LegacyView = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
			// Original View draws retail's Inventory on its retail UI host (#5142, #5387).
			const bool bPreview = LegacyView && LegacyView->IsRetailUiHosted();
			const bool bChangingView = bPreview != bInventoryRetailHosted;
			UAcTargetedUseDomain* TargetedUseDomain = bChangingView && Subsystem
				? Subsystem->GetDomain<UAcTargetedUseDomain>() : nullptr;
			if (TargetedUseDomain)
			{
				TargetedUseDomain->WithdrawInventoryClientQuestion();
			}
			InventoryWidget->SetRetailUiHost(bPreview ? Subsystem->GetDomain<UAcRetailUiDomain>() : nullptr);
			if (bChangingView)
			{
				const bool bOpenInNextView = bPreview ? bRetailInventoryOpen : bMattekarInventoryOpen;
				(bPreview ? bMattekarInventoryOpen : bRetailInventoryOpen) = InventoryWidget->IsInventoryOpen();
				// Remastered shows the pending question in the Inventory footer.
				const bool bNeedsQuestionFooter =
					!bPreview && TargetedUseDomain && TargetedUseDomain->HasActiveClientQuestion();
				InventoryWidget->SetInventoryOpen(bOpenInNextView || bNeedsQuestionFooter);
				bInventoryRetailHosted = bPreview;
			}
			if (bPreview)
			{
				// Retail titles the window with the character's name as the world gives it.
				const UAcWorldTooltipDomain* Names = Subsystem->GetDomain<UAcWorldTooltipDomain>();
				InventoryWidget->SetOriginalViewPlayerName(
					Names && Ctx.PlayerGuid != 0u ? Names->FindOwnName(Ctx.PlayerGuid) : FString());
			}
			const TSharedPtr<const IAcOriginalViewUiAppearance> Appearance =
				bPreview ? LegacyView->GetNativeUiPreviewAppearance() : nullptr;
			InventoryWidget->StageOriginalViewLayout(Appearance ? Appearance->FindRetailLayout(InventoryLayoutId) : nullptr,
				Appearance);
			InventoryWidget->SyncHostedRetailWindow();
		}
		HandleToggleKey();
	}
}

FString UAcInventoryDomain::DescribeItemArtLoading() const
{
	FString Text = FString::Printf(TEXT("pending=%d awaiting_build=%d"), PendingIconLoads.Num(), AwaitingBuildIcons.Num());
	if (!PendingIconLoads.IsEmpty())
	{
		Text += FString::Printf(TEXT(" pending_first=0x%08X"), PendingIconLoads.CreateConstIterator()->Key);
	}
	if (const UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr)
	{
		Text += FString::Printf(TEXT(" generation_moved=%d %s"),
			Assets->GetRuntimeItemIconResidencyGeneration() != LastRuntimeItemIconGeneration ? 1 : 0,
			*Assets->DescribeRuntimeItemIconBuild());
	}
	if (const UAcPaperDollPortraitDomain* Doll = Subsystem ? Subsystem->GetDomain<UAcPaperDollPortraitDomain>() : nullptr)
	{
		const FString Figure = Doll->DescribeRetailFigure();
		if (!Figure.IsEmpty())
		{
			Text += TEXT(" ") + Figure;
		}
	}
	return Text;
}

void UAcInventoryDomain::TickIconRefresh()
{
	// ADR 0033 P3 Interface Art: a runtime item-icon build completes asynchronously, so refresh the
	// icon widgets when the runtime item-icon residency generation advances -- a slot that resolved to
	// the cooked icon (or to nothing, in a base-only package) while the build was pending upgrades to
	// the resident runtime texture. Mirrors the ActionBar spell-icon refresh.
	bool bRetryPrewarm = false;
	if (UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr)
	{
		const uint64 ItemIconGeneration = Assets->GetRuntimeItemIconResidencyGeneration();
		if (ItemIconGeneration != LastRuntimeItemIconGeneration)
		{
			LastRuntimeItemIconGeneration = ItemIconGeneration;
			bRetryPrewarm = true;
			// #3560: only the icons whose build has settled can change, so only the slots drawing them re-resolve.
			TSet<uint32> Settled;
			for (TSet<uint32>::TIterator It = AwaitingBuildIcons.CreateIterator(); It; ++It)
			{
				if (!Assets->IsItemIconBuildPending(*It))
				{
					Settled.Add(*It);
					It.RemoveCurrent();
				}
			}
			if (!Settled.IsEmpty())
			{
				RefreshItemIconWidgets(&Settled);
			}
		}
	}
	// #3031: a failed icon load waits out its retry time (its own slots re-resolve once as it fails, without asking for
	// it again: HandleIconLoaded); when one comes due, refresh every icon widget once so it is asked for again, and art
	// fetched meanwhile shows with the inventory left idle.
	if (FailedIconLoads.TakeRetryDue(FPlatformTime::Seconds()))
	{
		bRetryPrewarm = true;
		RefreshItemIconWidgets();
	}
	// ADR 0027 P3 Interface Art: a requested-rendition change (Classic <-> Restored) or a
	// catalog / Local-set replacement (epoch bump) swaps the resolved icon provider without
	// any DID changing. ResolveItemIcon invalidates its DID-keyed caches on that change, but
	// an already-applied brush would linger on the previous provider until an unrelated
	// refresh; observe the provider signature here and refresh the open icon widgets so they
	// re-resolve. Mirrors the runtime-residency refresh above.
	if (Subsystem && Subsystem->GetWorld() && Subsystem->GetWorld()->GetGameInstance())
	{
		if (UMattekarRenditionSubsystem* Rendition =
				Subsystem->GetWorld()->GetGameInstance()
					->GetSubsystem<UMattekarRenditionSubsystem>())
		{
			const FMattekarRenditionStatusSnapshot& Status = Rendition->GetStatusSnapshotRef();
			uint8 RequestedInterfaceArt =
				static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
			for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
			{
				if (Family.Family == EMattekarRenditionFamily::InterfaceArt)
				{
					RequestedInterfaceArt = static_cast<uint8>(Family.Requested);
					break;
				}
			}
			if (RequestedInterfaceArt != LastObservedInterfaceArtRendition ||
				Status.CatalogEpoch != LastObservedIconCatalogEpoch)
			{
				const bool bFirstObservation =
					LastObservedInterfaceArtRendition == 0xFFu &&
					LastObservedIconCatalogEpoch == -1;
				LastObservedInterfaceArtRendition = RequestedInterfaceArt;
				LastObservedIconCatalogEpoch = Status.CatalogEpoch;
				if (!bFirstObservation)
				{
					RefreshItemIconWidgets();
				}
			}
		}
	}
	// #3483: a new inventory snapshot or icon provider gathers the carried items' icons again and asks for them; a
	// runtime build committing or a retry coming due asks again for those not resident yet.
	PrewarmCarriedItemIcons(bRetryPrewarm);
	WarmHoveredGroundObjectArt();
}

void UAcInventoryDomain::TickOperationResults(FAcBridgeInputWriter* Writer)
{
	if (Writer != nullptr)
	{
		TArray<FAcInventoryOperationResultState> Results;
		uint32 Dropped = 0;
		uint32 ResultFlags = 0;
		Writer->DrainInventoryOperationResults(LastResultSeq, Results, Dropped, ResultFlags);
		for (const FAcInventoryOperationResultState& Source : Results)
		{
			FAcUiInventoryOperationResult Result;
			Result.RequestId = static_cast<int64>(Source.RequestId);
			Result.Action = static_cast<int32>(Source.Action);
			Result.State = static_cast<int32>(Source.State);
			Result.Error = static_cast<int32>(Source.Error);
			Result.Flags = static_cast<int32>(Source.Flags);
			Result.SourceIid = static_cast<int64>(Source.SourceIid);
			Result.TargetIid = static_cast<int64>(Source.TargetIid);
			Result.NativeError = static_cast<int32>(Source.NativeError);
			Result.ObservedInventoryGeneration =
				static_cast<int64>(Source.ObservedInventoryGeneration);
			Result.ObservedExternalGeneration =
				static_cast<int64>(Source.ObservedExternalGeneration);
			Result.ObservedVendorGeneration =
				static_cast<int64>(Source.ObservedVendorGeneration);
			UE_LOG(LogAcInventory, Verbose,
				TEXT("Inventory result: request=%llu action=%d state=%d error=%d flags=0x%X"),
				Source.RequestId, Result.Action, Result.State, Result.Error, static_cast<uint32>(Result.Flags));
			Model->AppendOperationResult(Result);
			HandleBulkMoveResult(Result);
			HandleCompactionResult(Result);
			HandleLootAllResult(Result);
			GamepadLoot.HandleResult(*this, Result);
			HandleVendorSplitResult(Result);
			HandleGroundSplitResult(Result);
			HandleVendorTransactionResult(Result);
			HandleVendorCloseResult(Result);
			if (Result.Action == AC_INVENTORY_ACTION_VENDOR_COMMIT &&
				VendorWidget != nullptr)
			{
				VendorWidget->RefreshItemIcons();
			}
		}
		if (Dropped != 0u)
		{
			FAcUiInventoryOperationResult Overrun;
			Overrun.RequestId = Model->GetPendingRequestId();
			Overrun.Action = Model->GetPendingAction();
			Overrun.State = AC_INVENTORY_OPERATION_INDETERMINATE;
			Overrun.Error = AC_INVENTORY_ERROR_RESULT_OVERRUN;
			Overrun.Flags = static_cast<int32>(Dropped);
			Model->AppendOperationResult(Overrun);
			if (Vendor.Status.State == EAcVendorTransactionState::Running && !Vendor.bReconcilePending)
			{
				// The step's result may be among those lost: end it as unreported (a sale is then settled
				// from the pack and the purse). Between steps (the sale done, the purchase not yet sent)
				// what is unknown is the purchase.
				if (Vendor.RequestId != 0u)
				{
					FAcUiInventoryOperationResult Lost = Overrun;
					Lost.RequestId = static_cast<int64>(Vendor.RequestId);
					Lost.Action = AC_INVENTORY_ACTION_VENDOR_COMMIT;
					// Nothing says which snapshots it saw: a sale waits for fresh ones (or the wait's cap).
					Lost.ObservedVendorGeneration = static_cast<int64>(LastVendorGeneration + 1u);
					Lost.ObservedInventoryGeneration = FMath::Max<int64>(Model->GetGeneration(), 0) + 1;
					HandleVendorTransactionResult(Lost);
				}
				if (Vendor.Status.State == EAcVendorTransactionState::Running && !Vendor.bReconcilePending)
				{
					StopVendorTransaction(EAcVendorTransactionState::Failed, AcInventoryHelpers::VendorRefusalText(
						AC_INVENTORY_OPERATION_INDETERMINATE, AC_INVENTORY_ERROR_RESULT_OVERRUN, false,
						Vendor.Status.CompletedSteps > 0, {}).ToString());
				}
			}
			if (Compaction.Status.State == EAcInventoryCompactionState::Running ||
				Compaction.Status.State == EAcInventoryCompactionState::Cancelling)
			{
				StopCompaction(EAcInventoryCompactionState::Failed,
					TEXT("Compaction outcome is indeterminate because operation results were lost."));
			}
			if (BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
				BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling)
			{
				StopBulkMove(EAcInventoryBulkMoveState::Failed,
					TEXT("Bulk move outcome is indeterminate because operation results were lost."));
			}
			if (LootAll.Status.State == EAcInventoryLootAllState::Running ||
				LootAll.Status.State == EAcInventoryLootAllState::Cancelling)
			{
				StopLootAll(EAcInventoryLootAllState::Failed,
					TEXT("Loot All outcome is indeterminate because operation results were lost."),
					EAcInventoryLootAllStop::Unconfirmed);
			}
		}
		const uint32 ChangedResultFlags = ResultFlags ^ LastResultFlags;
		if ((ChangedResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u)
		{
			FAcUiInventoryOperationResult Pressure;
			Pressure.State = (ResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u
				? AC_INVENTORY_OPERATION_PENDING : AC_INVENTORY_OPERATION_SUCCEEDED;
			Pressure.Error = (ResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u
				? AC_INVENTORY_ERROR_RESULT_BACKPRESSURE : AC_INVENTORY_ERROR_NONE;
			Model->AppendOperationResult(Pressure);
			if ((ResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u &&
				(Compaction.Status.State == EAcInventoryCompactionState::Running ||
				 Compaction.Status.State == EAcInventoryCompactionState::Cancelling))
			{
				StopCompaction(EAcInventoryCompactionState::Failed,
					TEXT("Compaction stopped because result backpressure makes progress unsafe."));
			}
			if ((ResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u &&
				(BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
				 BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling))
			{
				StopBulkMove(EAcInventoryBulkMoveState::Failed,
					TEXT("Bulk move stopped because result backpressure makes progress unsafe."));
			}
			if ((ResultFlags & AC_INVENTORY_RESULTS_BACKPRESSURE) != 0u &&
				(LootAll.Status.State == EAcInventoryLootAllState::Running ||
				 LootAll.Status.State == EAcInventoryLootAllState::Cancelling))
			{
				StopLootAll(EAcInventoryLootAllState::Failed,
					TEXT("Loot All stopped because result backpressure makes progress unsafe."),
					EAcInventoryLootAllStop::Unconfirmed);
			}
		}
		LastResultFlags = ResultFlags;
	}
}

void UAcInventoryDomain::TickOperationSubmission()
{
	if (Compaction.bAwaitingSubmission &&
		Compaction.Status.State == EAcInventoryCompactionState::Running)
	{
		SubmitNextCompactionStep();
	}
	if (BulkMove.bAwaitingSubmission &&
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running)
	{
		SubmitNextBulkMoveStep();
	}
	if ((LootAll.Status.State == EAcInventoryLootAllState::Running ||
		 LootAll.Status.State == EAcInventoryLootAllState::Cancelling) && UiModel != nullptr)
	{
		const FAcUiActionBarState& ActionBar = UiModel->GetActionBar();
		uint32 AttackFlags = AC_INVENTORY_LOOT_INTERRUPT_NONE;
		if (ActionBar.Combat.bAttackInProgress) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_ATTACK_IN_PROGRESS;
		if (ActionBar.Combat.bBuilding) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_BUILDING;
		if (ActionBar.Combat.bRequestHeld) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_REQUEST_HELD;
		if (ActionBar.Combat.bServerPending) AttackFlags |= AC_INVENTORY_LOOT_INTERRUPT_SERVER_PENDING;
		if (AcInventoryLootShouldInterrupt(ActionBar.bValid, ActionBar.bCombatValid,
			static_cast<uint32>(ActionBar.CombatMode), AttackFlags, false))
		{
			RequestLootAllStop(TEXT("Loot All stopped because an attack began."),
				EAcInventoryLootAllStop::Attack);
		}
	}
	if (LootAll.Status.State == EAcInventoryLootAllState::Running &&
		LootAll.RequestId == 0u && !LootAll.bAwaitingSnapshot)
	{
		SubmitNextLootAllItem();
	}
}

void UAcInventoryDomain::TickExternalContainerSnapshot(FAcBridgeReader* Reader)
{
	FAcExternalContainerSnapshotState ExternalSnapshot;
	if (Reader->ReadExternalContainer(LastExternalSeq, ExternalSnapshot))
	{
		if (ExternalSnapshot.BridgeEpoch == 0u || ExternalSnapshot.Generation == 0u)
		{
			// The reader consumed a coherent malformed publish. Reset every
			// transition guard so no prior source pane or session can survive it.
			Model->ResetExternalSnapshot();
			LastPresentedExternalSession = 0u;
			LastExternalBridgeEpoch = 0u;
			LastExternalPlayerEpoch = 0u;
			LastExternalGeneration = 0u;
			LastExternalSessionGeneration = 0u;
			LastExternalRootIid = 0u;
			bLastExternalTerminal = false;
			RequestLootAllStop(TEXT("Loot All stopped because the external snapshot became invalid."),
				EAcInventoryLootAllStop::ContainerClosed);
		}
		else
		{
			const bool bSameEpoch =
				ExternalSnapshot.BridgeEpoch == LastExternalBridgeEpoch &&
				ExternalSnapshot.PlayerEpoch == LastExternalPlayerEpoch;
			if (!bSameEpoch && LastExternalBridgeEpoch != 0u)
			{
				LastPresentedExternalSession = 0u;
			}
			const bool bGenerationStale = bSameEpoch && LastExternalGeneration != 0u &&
				ExternalSnapshot.Generation <= LastExternalGeneration;
			const bool bSessionRegressed = bSameEpoch &&
				ExternalSnapshot.SessionGeneration < LastExternalSessionGeneration;
			const bool bRootReplacedInSession = bSameEpoch &&
				ExternalSnapshot.SessionGeneration != 0u &&
				ExternalSnapshot.SessionGeneration == LastExternalSessionGeneration &&
				LastExternalRootIid != 0u && ExternalSnapshot.RootIid != 0u &&
				ExternalSnapshot.RootIid != LastExternalRootIid;
			const bool bReopenedTerminalSession = bSameEpoch && bLastExternalTerminal &&
				ExternalSnapshot.SessionGeneration != 0u &&
				ExternalSnapshot.SessionGeneration == LastExternalSessionGeneration &&
				(ExternalSnapshot.bActive || ExternalSnapshot.bOpening);
			if (bGenerationStale || bSessionRegressed || bRootReplacedInSession ||
				bReopenedTerminalSession)
			{
				UE_LOG(LogAcInventory, Warning,
					TEXT("Inventory: rejected stale or replaced external-container session"));
				Model->ResetExternalSnapshot();
				RequestLootAllStop(TEXT("Loot All stopped because the external session changed unexpectedly."),
					EAcInventoryLootAllStop::ContainerClosed);
			}
			else
			{
				FAcUiExternalContainer Container;
				Container.bValid = ExternalSnapshot.bValid;
				Container.bComplete = ExternalSnapshot.bComplete;
				Container.bActive = ExternalSnapshot.bActive;
				Container.bOpening = ExternalSnapshot.bOpening;
				Container.bHouseStorage =
					(ExternalSnapshot.ExternalFlags & AC_EXTERNAL_CONTAINER_HOUSE_STORAGE) != 0u;
				Container.bHouseHook =
					(ExternalSnapshot.ExternalFlags & AC_EXTERNAL_CONTAINER_HOUSE_HOOK) != 0u;
				Container.Generation = static_cast<int64>(ExternalSnapshot.Generation);
				Container.SnapshotFlags = static_cast<int64>(ExternalSnapshot.Flags);
				Container.RootIid = static_cast<int64>(ExternalSnapshot.RootIid);
				Container.RequestedIid = static_cast<int64>(ExternalSnapshot.RequestedIid);
				Container.SessionGeneration =
					static_cast<int32>(ExternalSnapshot.SessionGeneration);
				Container.CloseReason = static_cast<int32>(ExternalSnapshot.CloseReason);
				Container.Wcid = static_cast<int64>(ExternalSnapshot.Wcid);
				Container.ItemType = static_cast<int64>(ExternalSnapshot.ItemType);
				Container.BaseIconDid = static_cast<int64>(ExternalSnapshot.BaseIconDid);
				Container.UnderlayIconDid = static_cast<int64>(ExternalSnapshot.UnderlayIconDid);
				Container.OverlayIconDid = static_cast<int64>(ExternalSnapshot.OverlayIconDid);
				Container.ClientFlags = static_cast<int64>(ExternalSnapshot.ClientFlags);
				Container.UiEffects = static_cast<int64>(ExternalSnapshot.UiEffects);
				Container.ItemCapacity = static_cast<int64>(ExternalSnapshot.ItemCapacity);
				Container.ContainerCapacity =
					static_cast<int64>(ExternalSnapshot.ContainerCapacity);
				Container.DirectCount = static_cast<int32>(ExternalSnapshot.DirectCount);
				Container.RecursiveCount = static_cast<int32>(ExternalSnapshot.RecursiveCount);
				Container.Name = ExternalSnapshot.Name;
				Model->ReplaceExternalSnapshot(Container,
					AcInventoryHelpers::CopyUiInventoryItems(ExternalSnapshot.Nodes));
				// requested/opening is only approach intent and may survive a
				// cancelled walk. Present the source only after the retail client
				// publishes an authoritative active ground container.
				if (ExternalSnapshot.bActive &&
					ExternalSnapshot.SessionGeneration != LastPresentedExternalSession)
				{
					LastPresentedExternalSession = ExternalSnapshot.SessionGeneration;
				}
				LastExternalBridgeEpoch = ExternalSnapshot.BridgeEpoch;
				LastExternalPlayerEpoch = ExternalSnapshot.PlayerEpoch;
				LastExternalGeneration = ExternalSnapshot.Generation;
				LastExternalSessionGeneration = ExternalSnapshot.SessionGeneration;
				LastExternalRootIid = ExternalSnapshot.RootIid;
				bLastExternalTerminal =
					ExternalSnapshot.CloseReason != AC_EXTERNAL_CLOSE_NONE;
			}
		}
	}
}

void UAcInventoryDomain::TickVendorSnapshot(FAcBridgeReader* Reader)
{
	FAcVendorSnapshotState VendorSnapshot;
	bool bSourceChanged = false;
	if (Reader->ReadVendor(LastVendorSeq, VendorSnapshot, bSourceChanged))
	{
		if (VendorSnapshot.BridgeEpoch == 0u || VendorSnapshot.Generation == 0u)
		{
			AdoptNativeVendorStage({});
			Model->ResetVendorSnapshot();
			LastVendorBridgeEpoch = 0u;
			LastVendorPlayerEpoch = 0u;
			LastVendorGeneration = 0u;
			LastVendorSessionGeneration = 0u;
			bLastVendorTerminal = false;
		}
		else
		{
			const bool bSameEpoch =
				VendorSnapshot.BridgeEpoch == LastVendorBridgeEpoch &&
				VendorSnapshot.PlayerEpoch == LastVendorPlayerEpoch;
			const bool bGenerationStale = bSameEpoch && LastVendorGeneration != 0u &&
				(VendorSnapshot.Generation < LastVendorGeneration ||
					(VendorSnapshot.Generation == LastVendorGeneration && !bSourceChanged));
			const bool bSessionRegressed = bSameEpoch &&
				VendorSnapshot.SessionGeneration < LastVendorSessionGeneration;
			const bool bReopenedTerminalSession = bSameEpoch && bLastVendorTerminal &&
				VendorSnapshot.SessionGeneration != 0u &&
				VendorSnapshot.SessionGeneration == LastVendorSessionGeneration &&
				VendorSnapshot.bActive;
			if (bGenerationStale || bSessionRegressed || bReopenedTerminalSession)
			{
				UE_LOG(LogAcInventory, Warning,
					TEXT("Inventory: rejected stale or reopened vendor session"));
				AdoptNativeVendorStage({});
				Model->ResetVendorSnapshot();
			}
			else
			{
				FAcUiVendor VendorView;
				VendorView.bValid = VendorSnapshot.bValid;
				VendorView.bComplete = VendorSnapshot.bComplete;
				VendorView.bActive = VendorSnapshot.bActive;
				VendorView.bAlternateCurrency = VendorSnapshot.bAlternateCurrency;
				VendorView.Generation = static_cast<int64>(VendorSnapshot.Generation);
				VendorView.SnapshotFlags = static_cast<int64>(VendorSnapshot.Flags);
				VendorView.VendorIid = static_cast<int64>(VendorSnapshot.VendorIid);
				VendorView.CurrencyWcid = static_cast<int64>(VendorSnapshot.CurrencyWcid);
				VendorView.SessionGeneration =
					static_cast<int32>(VendorSnapshot.SessionGeneration);
				VendorView.ResponseGeneration =
					static_cast<int32>(VendorSnapshot.ResponseGeneration);
				VendorView.CloseReason = static_cast<int32>(VendorSnapshot.CloseReason);
				VendorView.AvailableCurrency =
					static_cast<int64>(VendorSnapshot.AvailableCurrency);
				VendorView.StockCount = static_cast<int32>(VendorSnapshot.StockCount);
				VendorView.RecentlySoldCount =
					static_cast<int32>(VendorSnapshot.RecentlySoldCount);
				VendorView.PlayerSellCandidateCount =
					static_cast<int32>(VendorSnapshot.PlayerSellCandidateCount);
				VendorView.AcceptedItemTypes =
					static_cast<int64>(VendorSnapshot.AcceptedItemTypes);
				VendorView.MinimumValue = VendorSnapshot.MinimumValue;
				VendorView.MaximumValue = VendorSnapshot.MaximumValue;
				VendorView.bAcceptsMagic = VendorSnapshot.bAcceptsMagic;
				VendorView.BuyPriceMultiplier = VendorSnapshot.BuyPriceMultiplier;
				VendorView.SellPriceMultiplier = VendorSnapshot.SellPriceMultiplier;
				VendorView.CurrencyName = VendorSnapshot.CurrencyName;
				VendorView.VendorName = VendorSnapshot.VendorName;
				ApplyVendorView(VendorView, CopyUiVendorItems(VendorSnapshot.Items));
				LastVendorBridgeEpoch = VendorSnapshot.BridgeEpoch;
				LastVendorPlayerEpoch = VendorSnapshot.PlayerEpoch;
				LastVendorGeneration = VendorSnapshot.Generation;
				LastVendorSessionGeneration = VendorSnapshot.SessionGeneration;
				bLastVendorTerminal =
					VendorSnapshot.CloseReason != AC_VENDOR_CLOSE_NONE;
			}
		}
	}
}

void UAcInventoryDomain::ApplyVendorView(const FAcUiVendor& View, TArray<FAcUiVendorItem>&& Items)
{
	// A question waiting for the player belongs to its session: when the session ends or another
	// starts (nothing was sent, so no refresh is the commit's), it goes unanswered with it.
	const FAcUiVendor Prior = Model->GetVendor();
	if (Vendor.Status.State == EAcVendorTransactionState::AwaitingConfirmation &&
		(!View.bActive || View.VendorIid != Prior.VendorIid || View.SessionGeneration != Prior.SessionGeneration))
	{
		Vendor.Status = {};
	}
	// A finished trade's words belong to that vendor: they go when the vendor does (every sale's
	// answer starts a new session of the same vendor, so the session alone does not end them).
	const bool bFinished = Vendor.Status.State == EAcVendorTransactionState::Completed ||
		Vendor.Status.State == EAcVendorTransactionState::Failed;
	if (bFinished && (!View.bActive || View.VendorIid != Prior.VendorIid))
	{
		Vendor.Status = {};
	}
	// A split for sale belongs to its vendor too: when the vendor goes, the split-off stack stays in the pack.
	if (Vendor.SplitSale.IsActive() && (!View.bActive || View.VendorIid != Prior.VendorIid))
	{
		Vendor.SplitSale = {};
		Vendor.Status = {};
	}
	// The vendor answers every buy and sell with a fresh VendorInfo, the next session. While a commit
	// runs that refresh belongs to it, even when it lands before the step's result, so what is staged
	// (the purchase after a sale) stays.
	FAcNativeVendorStageView Stage;
	const bool bNative = GetNativeVendorInput() != nullptr;
	if (bNative)
	{
		if (!ReadNativeVendorStage(View, Stage))
		{
			Stage = {};
		}
		AdoptNativeVendorStage(Stage);
	}
	Model->ReplaceVendorSnapshot(View, MoveTemp(Items),
		Vendor.Status.State == EAcVendorTransactionState::Running, bNative ? &Stage : nullptr);
}

void UAcInventoryDomain::TickVendorFollowUp()
{
	TickVendorSplitSale();
	if (Vendor.bReconcilePending && Model)
	{
		// An unreported sale, settled once the snapshots its result saw are in (or after a short wait).
		const FAcUiInventoryOperationResult& Result = Vendor.ReconcileResult;
		const bool bCurrent = AcInventoryGenerationReached(static_cast<uint64>(Model->GetVendor().Generation),
			static_cast<uint64>(FMath::Max<int64>(Result.ObservedVendorGeneration, 0))) &&
			AcInventoryGenerationReached(static_cast<uint64>(Model->GetGeneration()),
				static_cast<uint64>(FMath::Max<int64>(Result.ObservedInventoryGeneration, 0)));
		if (!bCurrent && FPlatformTime::Seconds() < Vendor.ReconcileDeadline)
		{
			return;
		}
		Vendor.bReconcilePending = false;
		FinishVendorStep(Result);
		return;
	}
	// After both snapshot phases: the purchase names the vendor and inventory generations the model
	// holds, and the bridge refuses one the sale left behind as stale.
	if (!Vendor.bAwaitingSnapshot || Model == nullptr ||
		!AcInventoryGenerationReached(static_cast<uint64>(Model->GetVendor().Generation),
			Vendor.ExpectedGeneration) ||
		!AcInventoryGenerationReached(static_cast<uint64>(Model->GetGeneration()),
			Vendor.ExpectedInventoryGeneration))
	{
		return;
	}
	Vendor.bAwaitingSnapshot = false;
	if (!SubmitVendorSide(false))
	{
		StopVendorTransaction(EAcVendorTransactionState::Failed, NSLOCTEXT("MattekarVendor", "SoldBuyNotSent",
			"Sold. Your buy list couldn't go through; it's still here.").ToString());
	}
}

void UAcInventoryDomain::AdvanceBulkMoveAfterSnapshots()
{
	if (Model == nullptr)
	{
		return;
	}
	if (BulkMove.bAwaitingSnapshot && IsBulkMoveReconciled())
	{
		BulkMove.bAwaitingSnapshot = false;
		if (BulkMove.bTimeoutReconciliation)
		{
			FAcUiInventoryItem ActiveItem;
			// A store's item is found in the container, a move's in the packs.
			const bool bSourcePresent = BulkMove.bExternalDestination
				? Model->FindExternalItem(static_cast<int64>(BulkMove.ActiveSourceIid), ActiveItem)
				: Model->FindItem(static_cast<int64>(BulkMove.ActiveSourceIid), ActiveItem);
			const AcInventoryBulkMoveTimeoutResolution Resolution =
				AcInventoryResolveBulkMoveTimeout(
					true, bSourcePresent,
					bSourcePresent ? static_cast<uint32>(ActiveItem.ParentIid) : 0u,
					static_cast<uint32>(BulkMove.Status.DestinationIid), BulkMove.bActiveJoins);
			BulkMove.bTimeoutReconciliation = false;
			if (Resolution == AcInventoryBulkMoveTimeoutResolution::moved)
			{
				++BulkMove.Status.CompletedOperations;
				BulkMove.RemainingIids.Remove(BulkMove.ActiveSourceIid);
				BulkMove.ActiveSourceIid = 0u;
				if (BulkMove.bCancelRequested)
				{
					StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
						TEXT("Bulk move cancelled after reconciling the timed-out move."));
				}
				else
				{
					RebuildBulkMovePlan();
					SubmitNextBulkMoveStep();
				}
			}
			else
			{
				StopBulkMove(EAcInventoryBulkMoveState::Failed,
					TEXT("Bulk move stopped because the timed-out move remained indeterminate after an authoritative snapshot; no further requests were sent."));
			}
		}
		else if (BulkMove.bCancelRequested)
		{
			StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
				TEXT("Bulk move cancelled after reconciling the active move."));
		}
		else
		{
			RebuildBulkMovePlan();
			SubmitNextBulkMoveStep();
		}
	}
}

void UAcInventoryDomain::TickItemCooldowns(FAcBridgeReader* Reader)
{
	FAcItemCooldownsState Next;
	if (Reader->ReadItemCooldowns(LastItemCooldownsSeq, Next))
	{
		SetItemCooldowns(MoveTemp(Next));
	}
}

void UAcInventoryDomain::SetItemCooldowns(FAcItemCooldownsState&& Next)
{
	bool bSame = Next.bValid == ItemCooldowns.bValid && Next.Cooldowns.Num() == ItemCooldowns.Cooldowns.Num();
	for (int32 Index = 0; bSame && Index < Next.Cooldowns.Num(); ++Index)
	{
		const FAcItemCooldownEntry& A = Next.Cooldowns[Index];
		const FAcItemCooldownEntry& B = ItemCooldowns.Cooldowns[Index];
		bSame = A.CooldownId == B.CooldownId && A.Duration == B.Duration && A.Remaining == B.Remaining;
	}
	ItemCooldowns = MoveTemp(Next);
	if (!bSame)
	{
		ItemCooldownsChanged.Broadcast();
	}
}

void UAcInventoryDomain::TickInventorySnapshot(FAcBridgeReader* Reader)
{
	FAcInventorySnapshotState Snapshot;
	if (!Reader->ReadInventory(LastInventorySeq, Snapshot))
	{
		if (Model->IsValid())
		{
			const FAcInventoryBurdenState Burden = Reader->ResolveInventoryBurden(
				Model->GetPlayerIid(), Model->GetBridgeEpoch(), LastInventoryBurden);
			Model->UpdateBurden(Burden.Weight, Burden.Capacity, Burden.Encumbrance);
		}
		// A terminal result may arrive after both authoritative snapshots were already
		// accepted. Re-evaluate the cached model every tick so that ordering cannot
		// strand Loot All in its reconciliation state waiting for another mutation. A bulk store also waits
		// for the container's snapshot, which may land after the inventory's.
		AdvanceLootAllAfterSnapshots();
		AdvanceBulkMoveAfterSnapshots();
		return;
	}
	const bool bCompactionOpen = Compaction.Status.State == EAcInventoryCompactionState::Preview ||
		Compaction.Status.State == EAcInventoryCompactionState::Running ||
		Compaction.Status.State == EAcInventoryCompactionState::Cancelling;
	if (bCompactionOpen && Model->IsValid() &&
		(Snapshot.BridgeEpoch != Model->GetBridgeEpoch() ||
		 Snapshot.PlayerEpoch != Model->GetPlayerEpoch()))
	{
		StopCompaction(EAcInventoryCompactionState::Failed,
			TEXT("Compaction stopped because the bridge or player epoch changed."));
	}
	else if (Compaction.Status.State == EAcInventoryCompactionState::Preview &&
		Snapshot.Generation != Compaction.PreviewGeneration)
	{
		StopCompaction(EAcInventoryCompactionState::Cancelled,
			TEXT("Compaction preview expired because inventory changed; preview again."));
	}
	const bool bBulkMoveOpen =
		BulkMove.Status.State == EAcInventoryBulkMoveState::Preview ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Running ||
		BulkMove.Status.State == EAcInventoryBulkMoveState::Cancelling;
	if (bBulkMoveOpen && Model->IsValid() &&
		(Snapshot.BridgeEpoch != Model->GetBridgeEpoch() ||
		 Snapshot.PlayerEpoch != Model->GetPlayerEpoch()))
	{
		StopBulkMove(EAcInventoryBulkMoveState::Failed,
			TEXT("Bulk move stopped because the bridge or player epoch changed."));
	}
	else if (BulkMove.Status.State == EAcInventoryBulkMoveState::Preview &&
		Snapshot.Generation != BulkMove.PreviewGeneration)
	{
		StopBulkMove(EAcInventoryBulkMoveState::Cancelled,
			TEXT("Bulk move preview expired because inventory changed; preview again."));
	}
	LastInventoryBurden = {static_cast<int32>(Snapshot.CurrentBurden),
		static_cast<int32>(Snapshot.MaximumBurden), static_cast<int32>(Snapshot.EncumbranceState)};
	const FAcInventoryBurdenState Burden = Snapshot.bValid ? Reader->ResolveInventoryBurden(
		Snapshot.PlayerIid, Snapshot.BridgeEpoch, LastInventoryBurden) : LastInventoryBurden;
	TArray<FAcUiInventoryItem> Items = AcInventoryHelpers::CopyUiInventoryItems(Snapshot.Nodes);
	Model->ReplaceSnapshot(Snapshot.bValid, Snapshot.bComplete, Snapshot.Flags,
		Snapshot.BridgeEpoch, Snapshot.PlayerEpoch, Snapshot.PlayerIid, Snapshot.Generation,
		Burden.Weight, Burden.Capacity, Burden.Encumbrance,
		static_cast<int32>(Snapshot.MainPackFreeSlots),
		static_cast<int32>(Snapshot.ContainerFreeSlots),
		static_cast<int32>(Snapshot.ItemCapacity),
		static_cast<int32>(Snapshot.ContainerCapacity),
		static_cast<int32>(Snapshot.DirectCount),
		static_cast<int32>(Snapshot.EquippedCount),
		static_cast<int32>(Snapshot.RecursiveCount), MoveTemp(Items),
		Snapshot.HeritageGroup, Snapshot.AetheriaBitfield, Snapshot.Gender, Snapshot.PlayerKillerStatus);
	AdvanceLootAllAfterSnapshots();
	if (Compaction.bAwaitingSnapshot &&
		AcInventoryGenerationReached(Snapshot.Generation, Compaction.ExpectedGeneration))
	{
		Compaction.bAwaitingSnapshot = false;
		if (Compaction.bCancelRequested)
		{
			StopCompaction(EAcInventoryCompactionState::Cancelled,
				TEXT("Compaction cancelled after reconciling the active merge."));
		}
		else
		{
			RebuildCompactionPlan();
			SubmitNextCompactionStep();
		}
	}
	AdvanceBulkMoveAfterSnapshots();
	if (PendingDetailIid != 0)
	{
		FAcUiInventoryItem PendingItem;
		if (Model->GetPlayerEpoch() != PendingDetailEpoch ||
			!Model->FindItem(PendingDetailIid, PendingItem))
		{
			ClearPendingDetail(EAcUiInventoryDetailState::Stale, 0);
		}
	}
}

void UAcInventoryDomain::OnBridgeLost()
{
	VitalsPlayerGuid = 0u;
	bPlayerWasAlive = false;
	ComponentRestocks.Reset();
	DeactivatePresentationPreferenceScope();
	ClearStackSplit();
	if (LootAll.IsActive())
	{
		StopLootAll(EAcInventoryLootAllState::Failed,
			TEXT("Loot All stopped because the bridge disconnected."), EAcInventoryLootAllStop::Unconfirmed);
	}
	bCloseExternalAfterLootAll = false;
	DeferredCloseSession = 0;
	DeferredCloseDeadline = 0.0;
	VendorClose = {};
	VendorDrop = {};
	if (Compaction.IsOpen())
	{
		StopCompaction(EAcInventoryCompactionState::Failed,
			TEXT("Compaction stopped because the bridge disconnected."));
	}
	if (BulkMove.IsOpen())
	{
		StopBulkMove(EAcInventoryBulkMoveState::Failed,
			TEXT("Bulk move stopped because the bridge disconnected."));
	}
	if (Vendor.Status.State == EAcVendorTransactionState::Running ||
		Vendor.Status.State == EAcVendorTransactionState::AwaitingConfirmation)
	{
		StopVendorTransaction(EAcVendorTransactionState::Failed, NSLOCTEXT("MattekarVendor", "TradeDisconnected",
			"The trade stopped: the game disconnected.").ToString());
	}
	TeardownInventory();
	LastInventorySeq = ~0u;
	LastInventoryBurden = {};
	LastExternalSeq = ~0u;
	LastVendorSeq = ~0u;
	AdoptNativeVendorStage({});
	// The detail channel's seqlock restarts when a new writer process re-initializes the
	// section, so the next session can republish a seq this cursor already holds. Ingestion
	// is deferred until the new inventory identity is known, so without this reset
	// ReadItemDetails would edge-detect that reused seq as "already consumed" and silently
	// drop the first post-reconnect appraisal (same failure mode as the teleport-seq reload
	// reset).
	LastItemDetailSeq = ~0u;
	// #2679: the cooldowns the lost bridge published end with it.
	LastItemCooldownsSeq = ~0u;
	SetItemCooldowns(FAcItemCooldownsState());
	LastPresentedExternalSession = 0u;
	LastExternalBridgeEpoch = 0u;
	LastExternalPlayerEpoch = 0u;
	LastExternalGeneration = 0u;
	LastExternalSessionGeneration = 0u;
	LastExternalRootIid = 0u;
	bLastExternalTerminal = false;
	LastVendorBridgeEpoch = 0u;
	LastVendorPlayerEpoch = 0u;
	LastVendorGeneration = 0u;
	LastVendorSessionGeneration = 0u;
	bLastVendorTerminal = false;
	LastResultSeq = 0u;
	LastResultFlags = 0u;
	if (Model != nullptr)
	{
		Model->ResetSnapshot();
		Model->ResetExternalSnapshot();
		Model->ResetVendorSnapshot();
	}
	PendingDetailIid = 0;
	PendingDetailEpoch = 0u;
	PendingDetailDeadline = 0.0;
	PendingDetailRequestedAt = 0.0;
	bPendingDetailAwaitingSend = false;
	BackgroundAppraisal.Reset();
	BackgroundAppraisalQueuedPlatformSeconds = 0.0;
	BackgroundAppraisalEpoch = 0u;
}
