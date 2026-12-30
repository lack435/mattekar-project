// ============================================================================
// Inventory presentation, icons, and details (issue #525)
// ============================================================================

#include "AcInventoryDomain.h"
#include "AcCraftingDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterDomain.h"
#include "AcHousingDomain.h"
#include "AcLobbyDomain.h"
#include "AcMagicDomain.h"
#include "AcTargetHudDomain.h"
#include "AcUiWindowManager.h"
#include "AcWorldTooltipDomain.h"
#include "AcBridgeInput.h"
#include "AcInventory.h"
#include "AcUiInventoryModel.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidgetParts.h"
#include "AcUiModel.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StreamableManager.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarCursorSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Util/AcManifest.h"
#include "ac_bridge_protocol.h"

bool UAcInventoryDomain::IsInventoryVisible() const
{
	return InventoryWidget != nullptr &&
		InventoryWidget->GetVisibility() != ESlateVisibility::Collapsed;
}

void UAcInventoryDomain::SetInventoryVisible(bool bVisible)
{
	if (bVisible)
	{
		EnsureInventoryOnDemand();
	}
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->SetInventoryOpen(bVisible);
	}
}

void UAcInventoryDomain::RegisterWindowHooks(UAcUiWindowManager& WindowManager)
{
	const TWeakObjectPtr<UAcInventoryDomain> Weak(this);
	FAcUiWindowHooks Inventory;
	Inventory.Open = [Weak](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		UAcInventoryDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		(void)Tab;
		Domain->SetInventoryVisible(true);
		Outcome.Via = TEXT("UAcInventoryDomain::SetInventoryVisible(true)");
		return true;
	};
	Inventory.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcInventoryDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->SetInventoryVisible(false);
		Outcome.Via = TEXT("UAcInventoryDomain::SetInventoryVisible(false)");
		return true;
	};
	Inventory.Toggle = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcInventoryDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		Domain->ToggleInventory();
		Outcome.Via = TEXT("UAcInventoryDomain::ToggleInventory");
		return true;
	};
	// No tabs since the paper doll moved above the grid (P3-20c): ac_ui open takes no tab=N.
	Inventory.TabCount = 0;
	WindowManager.RegisterWindowHooks(TEXT("Inventory"), MoveTemp(Inventory));

	// Opened only by the server; closing is a server request the window then follows. While Loot
	// All runs, the close stops it first and waits for the Take in flight (a deferred close is a
	// pending request, so the Escape that asked for it stays with the window).
	FAcUiWindowHooks Container;
	Container.Close = [Weak](FAcUiControlOutcome& Outcome)
	{
		UAcInventoryDomain* Domain = Weak.Get();
		if (Domain == nullptr)
		{
			return false;
		}
		const EAcExternalCloseRequest Request = Domain->RequestExternalContainerClose();
		Outcome.bHasSubmitted = true;
		Outcome.bSubmitted = Request == EAcExternalCloseRequest::Submitted;
		Outcome.bRequestPending = Request == EAcExternalCloseRequest::Deferred ||
			Request == EAcExternalCloseRequest::AlreadyPending;
		Outcome.Via = TEXT("UAcInventoryDomain::RequestExternalContainerClose");
		return true;
	};
	WindowManager.RegisterWindowHooks(TEXT("ExternalContainer"), MoveTemp(Container));
	RegisterVendorWindowHooks(WindowManager);
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcInventoryDomain::ConnectForTesting(UAcUiWindowManager& WindowManager, UAcInventoryWidget& Widget)
{
	if (Model == nullptr)
	{
		Model = NewObject<UAcUiInventoryModel>(this);
		Model->SetActionOwner(this);
	}
	if (UiModel == nullptr)
	{
		// No selection, so no one to give to; transfers are evaluated as in game.
		UiModel = NewObject<UAcUiModel>(this);
	}
	InventoryWidget = &Widget;
	RegisterWindowHooks(WindowManager);
	BindLayoutWindowManager(&WindowManager);
}

void UAcInventoryDomain::BindLayoutWindowManagerForTesting(UAcUiWindowManager* WindowManager)
{
	BindLayoutWindowManager(WindowManager);
}
#endif

void UAcInventoryDomain::ToggleInventory()
{
	EnsureInventoryOnDemand();
	if (InventoryWidget != nullptr)
	{
		SetInventoryVisible(!InventoryWidget->IsInventoryOpen());
	}
}

FString UAcInventoryDomain::GetResolvedInventoryClassPath() const
{
	return ResolvedInventoryClass ? ResolvedInventoryClass->GetPathName() : FString();
}

void UAcInventoryDomain::EnsureInventoryOnDemand()
{
	if (bInventoryWindowsWanted)
	{
		EnsureInventory();
	}
}

void UAcInventoryDomain::EnsureInventory(bool bOneWindow)
{
	if (InventoryWidget != nullptr && ExternalContainerWidget != nullptr &&
		VendorWidget != nullptr)
	{
		return;
	}
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr || GEngine == nullptr || GEngine->GameViewport == nullptr)
	{
		return;
	}
	if (InventoryWidget == nullptr)
	{
		InventoryWidget = CreateWidget<UAcInventoryWidget>(World, ResolveInventoryClass());
		if (InventoryWidget != nullptr)
		{
			InventoryWidget->SetInventoryDomain(this);
			UAcUiWindowManager::PresentIn(Subsystem, InventoryWidget);
			InventoryWidget->SetInventoryOpen(false);
		}
		if (bOneWindow)
		{
			return;
		}
	}
	if (ExternalContainerWidget == nullptr)
	{
		ExternalContainerWidget = CreateWidget<UAcExternalContainerWidget>(
			World, UAcExternalContainerWidget::StaticClass());
		if (ExternalContainerWidget != nullptr)
		{
			ExternalContainerWidget->SetInventoryDomain(this);
			UAcUiWindowManager::PresentIn(Subsystem, ExternalContainerWidget);
		}
		if (bOneWindow)
		{
			return;
		}
	}
	if (VendorWidget == nullptr)
	{
		VendorWidget = CreateWidget<UAcVendorWidget>(
			World, UAcVendorWidget::StaticClass());
		if (VendorWidget != nullptr)
		{
			VendorWidget->SetInventoryDomain(this);
			UAcUiWindowManager::PresentIn(Subsystem, VendorWidget);
		}
	}
}

void UAcInventoryDomain::HandleToggleKey()
{
	// A missing window is built by ToggleInventory (the entry tick may not have reached it yet).
	if (Subsystem == nullptr)
	{
		return;
	}
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Focused.IsValid() && Focused->GetTypeAsString().Contains(TEXT("EditableText")))
		{
			return;
		}
	}
	UAcBridgeInput* Input = Subsystem->GetInputSource();
	if (Input != nullptr && Input->ConsumeActionPressed(TEXT("ui.inventory")))
	{
		ToggleInventory();
	}
}

void UAcInventoryDomain::TeardownInventory()
{
	if (VendorWidget != nullptr)
	{
		VendorWidget->RemoveFromParent();
		VendorWidget->SetInventoryDomain(nullptr);
		VendorWidget = nullptr;
	}
	if (ExternalContainerWidget != nullptr)
	{
		ExternalContainerWidget->RemoveFromParent();
		ExternalContainerWidget->SetInventoryDomain(nullptr);
		ExternalContainerWidget = nullptr;
	}
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->RemoveFromParent();
		InventoryWidget->SetInventoryDomain(nullptr);
		InventoryWidget = nullptr;
	}
}

TSubclassOf<UAcInventoryWidget> UAcInventoryDomain::ResolveInventoryClass()
{
	if (bInventoryClassResolved)
	{
		return ResolvedInventoryClass;
	}
	bInventoryClassResolved = true;
	ResolvedInventoryClass = UAcInventoryWidget::StaticClass();
	if (!InventoryWidgetClass.IsNull())
	{
		if (UClass* Loaded = InventoryWidgetClass.LoadSynchronous();
			Loaded != nullptr && Loaded->IsChildOf(UAcInventoryWidget::StaticClass()))
		{
			ResolvedInventoryClass = Loaded;
		}
	}
	return ResolvedInventoryClass;
}

static UTexture2D* PrepareInventoryIcon(UTexture2D* Texture)
{
	if (Texture != nullptr && Texture->Filter != TF_Nearest)
	{
		Texture->Filter = TF_Nearest;
		Texture->UpdateResource();
	}
	return Texture;
}

uint8 UAcInventoryDomain::GetRequestedInterfaceArtRendition() const
{
	// Interface Art is a per-target family: the coordinator pins its GLOBAL effective
	// rendition to Classic, so per-icon resolution is driven by the player's REQUESTED
	// rendition, with the resolver's downward walk doing per-target fallback (ADR 0027 P3).
	UMattekarRenditionSubsystem* Rendition =
		(Subsystem && Subsystem->GetWorld() && Subsystem->GetWorld()->GetGameInstance())
			? Subsystem->GetWorld()->GetGameInstance()
				  ->GetSubsystem<UMattekarRenditionSubsystem>()
			: nullptr;
	if (!Rendition)
	{
		return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
	}
	for (const FMattekarRenditionFamilyStatus& Family :
		Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::InterfaceArt)
		{
			return static_cast<uint8>(Family.Requested);
		}
	}
	return static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);
}

UAcMagicDomain* UAcInventoryDomain::FindMagicDomain() const
{
	if (MagicDomainForTesting != nullptr)
	{
		return MagicDomainForTesting;
	}
	return Subsystem != nullptr ? Subsystem->GetMagicDomain() : nullptr;
}

UAcCharacterDomain* UAcInventoryDomain::FindCharacterDomain() const
{
	if (CharacterDomainForTesting != nullptr)
	{
		return CharacterDomainForTesting;
	}
	return Subsystem != nullptr ? Subsystem->GetCharacterDomain() : nullptr;
}

UAcWorldTooltipDomain* UAcInventoryDomain::FindWorldTooltipDomain() const
{
	if (WorldTooltipForTesting)
	{
		return WorldTooltipForTesting;
	}
	return Subsystem ? Subsystem->GetDomain<UAcWorldTooltipDomain>() : nullptr;
}

FString UAcInventoryDomain::FindStackPluralName(int64 Iid) const
{
	return FindStackName(Iid).PluralName;
}

FAcWorldStackName UAcInventoryDomain::FindStackName(int64 Iid) const
{
	const UAcWorldTooltipDomain* WorldTooltip = FindWorldTooltipDomain();
	return WorldTooltip && Iid > 0 && Iid <= MAX_uint32 ? WorldTooltip->FindStackName(static_cast<uint32>(Iid))
		: FAcWorldStackName();
}

void UAcInventoryDomain::WantStackName(int64 Iid)
{
	if (UAcWorldTooltipDomain* WorldTooltip = FindWorldTooltipDomain())
	{
		WorldTooltip->WantStackName(Iid > 0 && Iid <= MAX_uint32 ? static_cast<uint32>(Iid) : 0u);
	}
}

void UAcInventoryDomain::NoteRetailSlotHovered(int64 Iid)
{
	const bool bWasOccupied = RetailHoveredIid > 0 && RetailHoveredIid <= MAX_uint32;
	const bool bIsOccupied = Iid > 0 && Iid <= MAX_uint32;
	RetailHoveredIid = Iid;
	if (bWasOccupied != bIsOccupied)
	{
		const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		if (UMattekarCursorSubsystem* Cursor = GameInstance ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
		{
			static const FName Owner(TEXT("cursor.retail_item_slot"));
			if (bIsOccupied)
			{
				Cursor->SetRoleLease(Owner, AC_CURSOR_ROLE_ACTION, 500, EMattekarCursorLeaseScope::NativeOriginal);
			}
			else
			{
				Cursor->ClearRoleLease(Owner);
			}
		}
	}
	SyncRetailHoveredStack(true);
}

void UAcInventoryDomain::SyncRetailHoveredStack(bool bForce)
{
	UAcWorldTooltipDomain* WorldTooltip = FindWorldTooltipDomain();
	if (!WorldTooltip)
	{
		return;
	}
	// Vendor goods omit the displayed stack size, so ask about them regardless of catalog availability.
	FAcUiInventoryItem Item;
	FAcUiVendorItem Goods;
	const bool bValidIid = RetailHoveredIid > 0 && RetailHoveredIid <= MAX_uint32;
	const bool bVendorGoods = bValidIid && Model && Model->FindVendorGoods(RetailHoveredIid, Goods);
	bool bStack = bValidIid && Model && (Model->FindItem(RetailHoveredIid, Item)
		|| Model->FindExternalItem(RetailHoveredIid, Item) || Model->FindTradeItem(RetailHoveredIid, Item)) && Item.StackSize > 1;
	if (bValidIid && !bStack && !bVendorGoods)
	{
		const UAcHousingDomain* Housing = HousingDomainForTesting ? HousingDomainForTesting.Get()
			: Subsystem ? Subsystem->GetHousingDomain() : nullptr;
		// A pending payment keeps its submitted rows visible after the game takes them from the pack.
		bStack = Housing && Housing->IsActionPending() && Housing->GetSubmittedItems().ContainsByPredicate(
			[this](const FAcUiInventoryItem& Submitted) { return Submitted.Iid == RetailHoveredIid && Submitted.StackSize > 1; });
	}
	const uint32 Want = bStack || bVendorGoods ? static_cast<uint32>(RetailHoveredIid) : 0u;
	if (bForce || Want != RetailHoveredStackWant)
	{
		RetailHoveredStackWant = Want;
		WorldTooltip->WantHoveredStackName(Want);
	}
}

const UAcMagicModel* UAcInventoryDomain::GetMagicModel() const
{
	const UAcMagicDomain* MagicDomain = FindMagicDomain();
	return MagicDomain != nullptr ? MagicDomain->GetModel() : nullptr;
}

const UAcCharacterModel* UAcInventoryDomain::GetCharacterModel() const
{
	const UAcCharacterDomain* CharacterDomain = FindCharacterDomain();
	return CharacterDomain != nullptr ? CharacterDomain->GetModel() : nullptr;
}

UTexture2D* UAcInventoryDomain::ResolveSpellIcon(uint32 IconId, bool bReversed, UMaterialInterface** OutReversedRim) const
{
	if (OutReversedRim)
	{
		*OutReversedRim = nullptr;
	}
	const UAcMagicDomain* MagicDomain = FindMagicDomain();
	return MagicDomain != nullptr && IconId != 0u ? MagicDomain->ResolveSpellIcon(IconId, bReversed, OutReversedRim)
		: nullptr;
}

UTexture2D* UAcInventoryDomain::ResolveItemIcon(uint32 IconDid, bool bRequired)
{
	UTexture2D* Texture = ResolveItemIconArt(IconDid, bRequired);
	// #3560: an icon a runtime build may still change is re-resolved when that build settles (TickIconRefresh).
	const UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	if (Assets && Assets->IsItemIconBuildPending(IconDid))
	{
		AwaitingBuildIcons.Add(IconDid);
	}
	else
	{
		AwaitingBuildIcons.Remove(IconDid);
	}
	return Texture;
}

UTexture2D* UAcInventoryDomain::ResolveItemIconArt(uint32 IconDid, bool bRequired)
{
	UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	const uint8 Requested = GetRequestedInterfaceArtRendition();
	const bool bClassic =
		Requested == static_cast<uint8>(EMattekarRenditionChoiceV1::Classic);

	// The resolved provider can change without any DID changing: either the REQUESTED
	// Interface Art rendition flips (Classic <-> Restored), or the catalog epoch bumps (a
	// catalog / Local-set replacement can swap the provider with the rendition unchanged --
	// the action-bar owner tracks this same epoch through its transition participant).
	int64 CatalogEpoch = 0;
	if (Subsystem && Subsystem->GetWorld() && Subsystem->GetWorld()->GetGameInstance())
	{
		if (UMattekarRenditionSubsystem* EpochRendition =
				Subsystem->GetWorld()->GetGameInstance()
					->GetSubsystem<UMattekarRenditionSubsystem>())
		{
			CatalogEpoch = EpochRendition->GetStatusSnapshotRef().CatalogEpoch;
		}
	}

	// ADR 0027 P3: the icon caches are keyed by DID only. When the resolved provider
	// changes (rendition flip or catalog-epoch bump), a cached entry would be stale (a
	// Classic texture after switching to Restored, a retained Restored path after switching
	// back, or a pre-replacement provider), and a pending load keyed by DID would block the
	// new request. Drop the DID-keyed caches so the Classic runtime route or Restored provider
	// paths below rebuild against the current provider.
	if (Requested != LastResolvedInterfaceArtRendition ||
		CatalogEpoch != LastResolvedIconCatalogEpoch)
	{
		for (TPair<uint32, TSharedPtr<FStreamableHandle>>& Pending : PendingIconLoads)
		{
			if (Pending.Value.IsValid())
			{
				Pending.Value->CancelHandle();
			}
		}
		PendingIconLoads.Reset();
		LoadedIcons.Reset();
		RequiredIconLoads.Reset();
		LoggedMissingIcons.Reset();
		FailedIconLoads.Reset();
		IconPaths.Reset();
		LastResolvedInterfaceArtRendition = Requested;
		LastResolvedIconCatalogEpoch = CatalogEpoch;
	}

	// ADR 0027 P3 Restored item icons: at a non-Classic requested rendition, resolve the
	// rendition provider (ResolveAcPortalIcon, usage Item) and route the load through the
	// ordinary soft-path flow below by overriding this DID's path. The runtime Classic
	// corpus stays the transient (while the restored texture streams) and the fallback
	// (for a DID with no restored provider). At Classic effective the runtime corpus is
	// the primary source, exactly as before (ADR 0033 P3).
	bool bRestoredPlanned = false;
	bool bRemasteredPlanned = false;
	if (!bClassic && Subsystem && Subsystem->GetWorld() &&
		Subsystem->GetWorld()->GetGameInstance())
	{
		if (UMattekarRenditionSubsystem* Rendition =
				Subsystem->GetWorld()->GetGameInstance()
					->GetSubsystem<UMattekarRenditionSubsystem>())
		{
			FMattekarRenditionAssetResolution Resolution;
			if (Rendition->ResolveAcPortalIcon(
					IconDid, EMattekarRenditionIconUsage::Item,
					static_cast<EMattekarRenditionChoiceV1>(Requested), Resolution) &&
				Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Classic)
			{
				if (Assets && UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, IconDid, 2))
				{
					if (UTexture2D* Restored = Assets->ResolveRestoredTexture(IconDid, 2))
					{
						return PrepareInventoryIcon(Restored);
					}
					// #3560: while the restored build may still land, a Classic one already built stands in, but none
					// is asked for: it would be thrown away, and each one queued delays every other icon behind it.
					// A restored build that fails moves the residency generation, so the slot asks again here.
					return PrepareInventoryIcon(Assets->IsRestoredTexturePending(IconDid, 2)
						? Assets->FindResidentItemIconTexture(IconDid) : Assets->ResolveItemIconTexture(IconDid));
				}
				IconPaths.Add(IconDid, FSoftObjectPath(Resolution.ObjectPath));
				bRestoredPlanned = true;
				bRemasteredPlanned = Resolution.EffectiveRendition == EMattekarRenditionChoiceV1::Remastered;
			}
		}
	}

	// Runtime item-icon texture (ACTX corpus keyed by icon DID). Primary at Classic; when a
	// restored provider is planned it is skipped here and used only as the transient below.
	bool bRuntimeMayStillResolve = false;
	if (Assets && !bRestoredPlanned)
	{
		if (UTexture2D* Runtime = Assets->ResolveItemIconTexture(IconDid))
		{
			return PrepareInventoryIcon(Runtime);
		}
		bRuntimeMayStillResolve = Assets->IsItemIconRuntimeReady() &&
			!Assets->IsItemIconRuntimeFailed(IconDid);
	}
	if (TObjectPtr<UTexture2D>* Loaded = LoadedIcons.Find(IconDid))
	{
		// Authored textures carry their own filtering; pixel art keeps its nearest sampler.
		return bRemasteredPlanned ? Loaded->Get() : PrepareInventoryIcon(Loaded->Get());
	}
	if (bRequired)
	{
		RequiredIconLoads.Add(IconDid);
	}
	const FSoftObjectPath* Path = IconPaths.Find(IconDid);
	if (Path != nullptr)
	{
		if (UTexture2D* Texture = Cast<UTexture2D>(Path->ResolveObject()))
		{
			if (!bRemasteredPlanned)
			{
				PrepareInventoryIcon(Texture);
			}
			LoadedIcons.Add(IconDid, Texture);
			RequiredIconLoads.Remove(IconDid);
			return Texture;
		}
	}
	if (Path != nullptr && IconStreamableManager != nullptr && !PendingIconLoads.Contains(IconDid) &&
		FailedIconLoads.CanRequest(IconDid, *Path, FPlatformTime::Seconds()))
	{
		// Pending from the request until its callback removes it, even one that runs inside the request (#3036).
		PendingIconLoads.Add(IconDid, nullptr);
		TSharedPtr<FStreamableHandle> Handle = IconStreamableManager->RequestAsyncLoad(*Path,
			FStreamableDelegate::CreateUObject(this, &UAcInventoryDomain::HandleIconLoaded, IconDid));
		KeepPendingLoad(PendingIconLoads, IconDid, MoveTemp(Handle));
		// A callback that ran inside the request has landed it already: return it, not a Classic fallback.
		if (TObjectPtr<UTexture2D>* Landed = LoadedIcons.Find(IconDid))
		{
			return bRemasteredPlanned ? Landed->Get() : PrepareInventoryIcon(Landed->Get());
		}
	}
	// Suppress only a retryable runtime null. An unavailable archive or typed per-DID failure
	// retains the inventory-level missing-base diagnostic (the resolver also logs typed detail).
	else if (Path == nullptr && !bRuntimeMayStillResolve && bRequired &&
		!LoggedMissingIcons.Contains(IconDid))
	{
		LoggedMissingIcons.Add(IconDid);
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory: missing base icon 0x%08X; using diagnostic fallback"), IconDid);
	}
	// While a restored icon streams in, show an already built Classic texture rather than a blank slot. #3560: a
	// Classic build is asked for only once the restored load is not in flight (it failed, or could not start); asking
	// with every load queued a build per icon that the landing load made useless.
	if (bRestoredPlanned && Assets != nullptr)
	{
		UTexture2D* Runtime = PendingIconLoads.Contains(IconDid)
			? Assets->FindResidentItemIconTexture(IconDid) : Assets->ResolveItemIconTexture(IconDid);
		if (Runtime)
		{
			return PrepareInventoryIcon(Runtime);
		}
	}
	return nullptr;
}

bool UAcInventoryDomain::IsItemArtLoading() const
{
	if (!PendingIconLoads.IsEmpty())
	{
		return true;
	}
	const UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	// A commit TickIconRefresh has not seen yet is art the slots do not show yet.
	return Assets && (Assets->IsRuntimeItemIconBuilding() ||
		Assets->GetRuntimeItemIconResidencyGeneration() != LastRuntimeItemIconGeneration);
}

bool UAcInventoryDomain::IsItemIconLoading(uint32 IconDid) const
{
	if (PendingIconLoads.Contains(IconDid))
	{
		return true;
	}
	const UAcAssetLibrary* Assets = Subsystem ? Subsystem->GetDomain<UAcAssetLibrary>() : nullptr;
	return Assets && Assets->IsItemIconBuildPending(IconDid);
}

UTexture2D* UAcInventoryDomain::ResolveDropVerdictArt(EAcUiItemSlotDrop Verdict, bool bShortcut)
{
	const uint32 Did = AcInventoryHelpers::DropVerdictArtDid(Verdict, bShortcut);
	return Did != 0u ? ResolveItemIcon(Did, false) : nullptr;
}

UTexture2D* UAcInventoryDomain::ResolveSellStateArt()
{
	return ResolveItemIcon(AcInventoryHelpers::SellStateArtDid, false);
}

void UAcInventoryDomain::PrewarmDropVerdictArt()
{
	for (const EAcUiItemSlotDrop Verdict : {EAcUiItemSlotDrop::Accept, EAcUiItemSlotDrop::Into, EAcUiItemSlotDrop::Reject})
	{
		ResolveDropVerdictArt(Verdict);
	}
	ResolveDropVerdictArt(EAcUiItemSlotDrop::Accept, true);
}

void UAcInventoryDomain::PrewarmCarriedItemIcons(bool bRetryPending)
{
	if (Model == nullptr || !Model->IsValid() || !Model->IsComplete())
	{
		return;
	}
	if (Model->GetPlayerEpoch() != PrewarmedPlayerEpoch || Model->GetGeneration() != PrewarmedGeneration ||
		LastObservedInterfaceArtRendition != PrewarmedInterfaceArtRendition ||
		LastObservedIconCatalogEpoch != PrewarmedIconCatalogEpoch)
	{
		PrewarmedPlayerEpoch = Model->GetPlayerEpoch();
		PrewarmedGeneration = Model->GetGeneration();
		PrewarmedInterfaceArtRendition = LastObservedInterfaceArtRendition;
		PrewarmedIconCatalogEpoch = LastObservedIconCatalogEpoch;
		PrewarmPendingIcons.Reset();
		// Every layer a slot's art draws (backdrop, effect, underlay, base, overlay), as AcInventoryHelpers::ItemArt asks.
		for (const FAcUiInventoryItem& Item : Model->GetItems())
		{
			AcInventoryHelpers::ItemArt(Item, [this](int64 Did, bool bRequired) -> UTexture2D*
			{
				(void)bRequired;
				PrewarmPendingIcons.Add(static_cast<uint32>(Did));
				return nullptr;
			});
		}
		PrewarmQueue = PrewarmPendingIcons.Array();
	}
	else if (bRetryPending && PrewarmQueue.IsEmpty())
	{
		PrewarmQueue = PrewarmPendingIcons.Array();
	}
	// Not required: an icon no slot shows yet logs nothing if it is missing. ResolveItemIcon starts each load once,
	// keeps a failed one to its retry time (#3031), and starts over after a provider change. A soft load that lands
	// takes its DID off the pending set itself (HandleIconLoaded).
	const int32 Count = FMath::Min(PrewarmQueue.Num(), PrewarmResolvesPerFrame);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const uint32 IconDid = PrewarmQueue[Index];
		if (PrewarmPendingIcons.Contains(IconDid) && ResolveItemIcon(IconDid, false) != nullptr)
		{
			PrewarmPendingIcons.Remove(IconDid);
		}
	}
	PrewarmQueue.RemoveAt(0, Count, EAllowShrinking::No);
}

uint64 UAcInventoryDomain::GetInventoryContentRebuildCount() const
{
	return InventoryWidget != nullptr ? InventoryWidget->GetContentRebuildCount() : 0u;
}

uint64 UAcInventoryDomain::GetInventoryContentApplyCount() const
{
	return InventoryWidget != nullptr ? InventoryWidget->GetContentApplyCount() : 0u;
}

void UAcInventoryDomain::IngestItemDetails(FAcBridgeReader* Reader)
{
	if (Reader == nullptr || Model == nullptr)
	{
		return;
	}
	// Do NOT consume the channel before the model has an identity. This runs ahead of
	// ReadInventory (details must arrive when the inventory generation is unchanged), so
	// on the first ticks the model has no snapshot yet and GetPlayerEpochForRequest()
	// returns 0. Reading here would advance LastItemDetailSeq, drop every record on the
	// epoch check below, and never re-read them -- the seq is one-shot, so the loss is
	// permanent. Leaving the seq alone lets the same publish be picked up once the model
	// is established.
	const int64 PlayerEpoch = Model->GetPlayerEpochForRequest();
	if (PlayerEpoch == 0)
	{
		return;
	}
	FAcItemDetailSnapshotState Details;
	if (!Reader->ReadItemDetails(LastItemDetailSeq, Details))
	{
		return;
	}
	if (Details.bOverflowed)
	{
		++ItemDetailOverflowCount;
	}
	for (const FAcItemDetailRecordState& Record : Details.Records)
	{
		// Invariant 10: an IID from a previous identity is not an actionable handle.
		if (static_cast<int64>(Record.PlayerEpoch) != PlayerEpoch)
		{
			continue;
		}
		// Merge for the same reason HandleAppraisal does: the armor/weapon half may
		// already be cached from the UI-event ring, and replacing the record would
		// discard it.
		FAcUiInventoryDetail Detail;
		const bool bHadDetail = Model->GetItemDetail(static_cast<int64>(Record.Iid), Detail);
		if (!bHadDetail)
		{
			Detail = FAcUiInventoryDetail{};
		}
		// Every publish carries every cached record, so most are ones already ingested. Only a
		// newer record is an appraisal that just arrived: it alone refreshes the timestamp the
		// mana refresh reads and answers the background queue (ADR 0046 P3-14b).
		const bool bFresh = !bHadDetail ||
			static_cast<int64>(Record.DetailGeneration) > Detail.SourceGeneration;
		if (!bFresh)
		{
			// Nothing in it changed: one appraisal, a plugin's too, must not redraw every item's detail (#9325).
			continue;
		}
		Detail.Iid = static_cast<int64>(Record.Iid);
		Detail.PlayerEpoch = PlayerEpoch;
		Detail.SourceGeneration = static_cast<int64>(Record.DetailGeneration);
		Detail.LastRefreshedSeconds = static_cast<float>(GetWorldSeconds());
		// ADR 0017 P9b2: this channel owns ONLY the v60 fields. It must not write bSuccess or the
		// appraisal channel's status (AppraisalState/mask/AppraisalErrorCode) -- those belong to
		// HandleAppraisal, and clobbering them here would lose the armor/weapon half. The overall
		// State is recomputed from both channels below rather than forced Known.
		Detail.RestrictionState = static_cast<int32>(Record.RestrictionState);
		Detail.MagicState = static_cast<int32>(Record.MagicState);
		Detail.TextState = static_cast<int32>(Record.TextState);
		Detail.Flags = static_cast<int32>(Record.Flags);
		Detail.ErrorCode = static_cast<int32>(Record.ErrorCode);
		Detail.ValuePresentMask = static_cast<int32>(Record.ValuePresentMask);
		Detail.Values = Record.Values;
		Detail.Spells.Reset();
		Detail.Spells.Reserve(Record.Spells.Num());
		for (uint32 Spell : Record.Spells)
		{
			Detail.Spells.Add(static_cast<int64>(Spell));
		}
		Detail.Text = Record.Text;
		Detail.EnchantState = static_cast<int32>(Record.EnchantState);
		Detail.ArmorEnchantBits = static_cast<int32>(Record.ArmorEnchantBits);
		Detail.WeaponEnchantBits = static_cast<int32>(Record.WeaponEnchantBits);
		Detail.ResistEnchantBits = static_cast<int32>(Record.ResistEnchantBits);
		Detail.Extras = Record.Extras;
		UAcUiInventoryModel::RecomputeOverallState(Detail);

		// This channel fires for EVERY client appraisal, including retail examines and
		// client-UI mouse-overs UE never asked for. An unsolicited record updates the
		// cache but must not complete a pending request -- and a record no newer than
		// the generation observed at submission must not complete it either, or a
		// queued stale answer satisfies a fresh question. Clear the slot BEFORE the broadcast so
		// the synchronous repaint sees not-in-flight (symmetric with the request/appraisal paths).
		const bool bMatchesPending = PendingDetailIid != 0 &&
			Detail.Iid == PendingDetailIid &&
			Record.DetailGeneration > PendingDetailBaselineGeneration;
		if (bMatchesPending)
		{
			PendingDetailIid = 0;
			PendingDetailEpoch = 0;
			PendingDetailDeadline = 0.0;
			PendingDetailRequestedAt = 0.0;
			bPendingDetailAwaitingSend = false;
			PendingDetailBaselineGeneration = 0;
		}
		// Before the broadcast, for the same reason: a repaint must not see it still in flight.
		BackgroundAppraisal.NoteAppraisal(Detail.Iid, GetWorldSeconds());
		Model->SetItemDetail(Detail);
	}
}

void UAcInventoryDomain::KeepPendingLoad(
	TMap<uint32, TSharedPtr<FStreamableHandle>>& PendingLoads, uint32 IconDid, TSharedPtr<FStreamableHandle> Handle)
{
	if (TSharedPtr<FStreamableHandle>* Pending = PendingLoads.Find(IconDid))
	{
		if (Handle.IsValid())
		{
			*Pending = MoveTemp(Handle);
		}
		else
		{
			PendingLoads.Remove(IconDid);
		}
	}
}

void UAcInventoryDomain::HandleIconLoaded(uint32 IconDid)
{
	TSharedPtr<FStreamableHandle> Handle;
	PendingIconLoads.RemoveAndCopyValue(IconDid, Handle);
	if (Handle.IsValid())
	{
		if (UTexture2D* Texture = Cast<UTexture2D>(Handle->GetLoadedAsset()))
		{
			LoadedIcons.Add(IconDid, Texture);
		}
	}
	else if (const FSoftObjectPath* Path = IconPaths.Find(IconDid))
	{
		if (UTexture2D* Texture = Cast<UTexture2D>(Path->ResolveObject()))
		{
			LoadedIcons.Add(IconDid, Texture);
		}
	}
	const bool bRequired = RequiredIconLoads.Remove(IconDid) > 0;
	if (!LoadedIcons.Contains(IconDid))
	{
		// #3031: the failed path waits out its retry time, so resolving the icon again does not re-request it (a
		// failure -> refresh -> request cycle every frame for every missing icon was the bug).
		if (const FSoftObjectPath* Path = IconPaths.Find(IconDid))
		{
			FailedIconLoads.NoteFailed(IconDid, *Path, FPlatformTime::Seconds());
		}
		if (bRequired && !LoggedMissingIcons.Contains(IconDid))
		{
			LoggedMissingIcons.Add(IconDid);
			UE_LOG(LogAcInventory, Warning,
				TEXT("Inventory: failed to load base icon 0x%08X; using diagnostic fallback"), IconDid);
		}
		// The slots drawing it re-resolve once: their loading throbber gives way to a Classic stand-in already built,
		// a throbber still turning for one to build (#3560: no Classic build was asked for while the load was in
		// flight; resolving now asks, and its slots re-resolve when it settles), or the missing-art mark.
		TSet<uint32> Changed;
		Changed.Add(IconDid);
		RefreshItemIconWidgets(&Changed);
		return;
	}
	// #3483: a prewarmed icon is resident now; nothing else waiting is asked for again on its account.
	PrewarmPendingIcons.Remove(IconDid);
	// #3560: only the slots that draw this icon change.
	TSet<uint32> Changed;
	Changed.Add(IconDid);
	RefreshItemIconWidgets(&Changed);
}

void UAcInventoryDomain::RefreshItemIconWidgets(const TSet<uint32>* ChangedIcons)
{
	// #2525: every path that can change an item's art comes here (a soft load landing, a runtime icon build
	// committing, a provider change), so the slots outside these windows hear it too. The runtime build is
	// how Classic icons arrive, so an item shortcut filled at login before its icon was built showed the
	// missing-art "!" until a drag rebuilt it.
	ItemIconsChanged.Broadcast();
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->RefreshItemIcons(ChangedIcons);
	}
	if (ExternalContainerWidget != nullptr)
	{
		ExternalContainerWidget->RefreshItemIcons();
	}
	if (VendorWidget != nullptr)
	{
		VendorWidget->RefreshItemIcons();
	}
}

bool UAcInventoryDomain::RequestItemDetails(int64 Iid)
{
	if (Model == nullptr || UiModel == nullptr || !Model->IsComplete() || PendingDetailIid != 0)
	{
		return false;
	}
	FAcUiInventoryItem Item;
	if (!Model->FindItem(Iid, Item))
	{
		return false;
	}
	// ADR 0017 P9b2, in strict order:
	// (1) Load the existing record and latch its generation as the baseline FIRST. Only a strictly
	//     newer record may complete this request -- a record already queued for this IID (a retail
	//     examine a moment earlier) predates the question and must not answer it.
	FAcUiInventoryDetail Detail;
	if (!Model->GetItemDetail(Iid, Detail))
	{
		Detail = FAcUiInventoryDetail{};
		Detail.Iid = Iid;
	}
	PendingDetailBaselineGeneration = static_cast<uint32>(Detail.SourceGeneration);
	// (2) CLAIM the single-flight slot BEFORE broadcasting. SetItemDetail(Pending) re-enters
	//     ApplyDetails synchronously, which may try to lazily appraise an occupant; with the slot
	//     already claimed, that nested RequestItemDetails hits the PendingDetailIid != 0 gate and
	//     no-ops instead of stealing the slot from this user request.
	PendingDetailEpoch = Model->GetPlayerEpoch();
	PendingDetailIid = Iid;
	PendingDetailRequestedAt = FPlatformTime::Seconds();
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	bPendingDetailAwaitingSend = Lobby != nullptr && Lobby->HasNativeAppraisalSpacing();
	PendingDetailDeadline = PendingDetailRequestedAt + 10.0;
	// ADR 0046 P3-14b: an explicit Inspect also lets the background queue ask about this item again (#7488: this
	// item alone).
	BackgroundAppraisal.ForgetUnanswered(Iid);
	// (3) Broadcast Pending MERGED onto the existing record, preserving BOTH channels' cached
	//     fields so cached comparison keeps showing during the re-fetch (invariant 11). Never write
	//     Text -- the failure/waiting banners are rendered locally by the widget.
	Detail.PlayerEpoch = PendingDetailEpoch;
	Detail.State = EAcUiInventoryDetailState::Pending;
	Model->SetItemDetail(Detail);
	UiModel->Examine(Iid);
	return true;
}

void UAcInventoryDomain::ExamineItem(int64 Iid)
{
	FAcUiInventoryItem Item;
	const bool bOwned = Model != nullptr && Model->FindItem(Iid, Item);
	// While another item's answer is out this one is asked about beside it.
	if (!bOwned || (!RequestItemDetails(Iid) && PendingDetailIid != Iid))
	{
		SendClientObjectCommand(AC_USE_VERB_EXAMINE, Iid);
	}
	if (UAcTargetHudDomain* const TargetHud = Subsystem ? Subsystem->GetDomain<UAcTargetHudDomain>() : nullptr)
	{
		TargetHud->Inspect(Iid, FindObjectName(Iid));
	}
}

void UAcInventoryDomain::SelectOtherItem(int64 Iid)
{
	// The main pack's object is the player, who stands in the world: opening it isn't choosing them over a pad's target.
	if (const UAcBridgeInput* Pad = GetGamepadInUse(); Pad && Model && Iid == Model->GetPlayerIid() && Pad->HasGamepadWorldTarget())
	{
		return;
	}
	SendClientObjectCommand(AC_USE_VERB_SELECT, Iid);
}

void UAcInventoryDomain::SendClientObjectCommand(uint32 Verb, int64 Iid)
{
	if (ObjectCommandSinkForTesting)
	{
		ObjectCommandSinkForTesting(Verb, static_cast<uint32>(Iid));
		return;
	}
	if (UiModel == nullptr)
	{
		return;
	}
	if (Verb == AC_USE_VERB_EXAMINE)
	{
		UiModel->Examine(Iid);
	}
	else if (Verb == AC_USE_VERB_SELECT)
	{
		UiModel->Select(Iid);
	}
	else if (Verb == AC_USE_VERB_USE && Subsystem)
	{
		Subsystem->SendObjectCommand(Verb, static_cast<uint32>(Iid));
	}
}

int64 UAcInventoryDomain::GetSelectedItemIid() const
{
	return InventoryWidget != nullptr ? InventoryWidget->GetSelectedItemIid() : 0;
}

void UAcInventoryDomain::RefreshStoreAction()
{
	if (ExternalContainerWidget != nullptr)
	{
		ExternalContainerWidget->RefreshStoreAvailability();
	}
}

bool UAcInventoryDomain::SelectItemForDetails(int64 Iid)
{
	if (InventoryWidget == nullptr)
	{
		return false;
	}
	InventoryWidget->SelectItem(Iid);
	return true;
}

void UAcInventoryDomain::HandleAppraisal(const FAcUiAppraisal& Appraisal)
{
	if (Model == nullptr || Appraisal.Iid <= 0)
	{
		return;
	}
	// The player's items, the open vendor's goods (#2321) and the open container's items (#2325), whose
	// tooltips read the same details.
	FAcUiInventoryItem Item;
	FAcUiVendorItem Goods;
	if (!Model->FindItem(Appraisal.Iid, Item) && !Model->FindVendorGoods(Appraisal.Iid, Goods) &&
		!Model->IsOpenExternalItem(Appraisal.Iid))
	{
		// A world creature's (its level, for the target frame and the world tooltip): the queue's request is answered.
		BackgroundAppraisal.NoteAppraisal(Appraisal.Iid, GetWorldSeconds());
		return;
	}
	// ADR 0017 P9b1: MERGE, do not replace. One appraisal arrives as two halves on two
	// transports -- armor/weapon on the UI-event ring, requirements/spells on the detail
	// snapshot -- and either can land first. Overwriting the record here would discard
	// whichever half got there first.
	//
	// Note this deliberately no longer requires the appraisal to be the pending one. The
	// old guard dropped every unsolicited appraisal on the floor, and once the detail
	// channel can clear PendingDetailIid first it would have started dropping solicited
	// ones too, losing the armor and weapon numbers for the very request that asked.
	FAcUiInventoryDetail Detail;
	if (!Model->GetItemDetail(Appraisal.Iid, Detail))
	{
		Detail = FAcUiInventoryDetail{};
		Detail.Iid = Appraisal.Iid;
	}
	Detail.PlayerEpoch = Model->GetPlayerEpoch();
	Detail.LastRefreshedSeconds = GetWorld() != nullptr
		? GetWorld()->GetTimeSeconds() : 0.0f;

	// ADR 0017 P9b2: the appraisal channel is owned end-to-end by the model helper. It merges each
	// field behind its bHas* guard, records per-field presence (AppraisalPresentMask), routes a
	// failed appraisal to MarkAppraisalFailed, and recomputes the overall State from both channels.
	// The domain no longer open-codes the merge or the State/Text, so the v60 half is never touched.
	UAcUiInventoryModel::ApplyAppraisalToDetail(Detail, Appraisal);

	// Completing the request is a SEPARATE decision from merging the data. Only the appraisal we
	// actually asked for, under the epoch we asked under, closes it. Clear the in-flight slot
	// BEFORE the broadcast so the synchronous repaint sees not-in-flight and renders real deltas
	// (symmetric with RequestItemDetails, which claims the slot before its Pending broadcast).
	if (Appraisal.Iid == PendingDetailIid && Model->GetPlayerEpoch() == PendingDetailEpoch)
	{
		PendingDetailIid = 0;
		PendingDetailEpoch = 0u;
		PendingDetailDeadline = 0.0;
		PendingDetailRequestedAt = 0.0;
		bPendingDetailAwaitingSend = false;
		PendingDetailBaselineGeneration = 0u;
	}
	BackgroundAppraisal.NoteAppraisal(Appraisal.Iid, GetWorldSeconds());
	Model->SetItemDetail(Detail);
}

void UAcInventoryDomain::ClearPendingDetail(EAcUiInventoryDetailState State, int32 ErrorCode)
{
	if (Model != nullptr && PendingDetailIid != 0)
	{
		// ADR 0017 P9b2: SetItemDetail REPLACES the record, so load the cached one and mutate it --
		// the old code broadcast a minimal record and silently wiped the cached v60/appraisal
		// fields. The UI renders failure/timeout banners locally, so nothing is written to Text.
		const int64 Iid = PendingDetailIid;
		const uint32 Epoch = PendingDetailEpoch;
		// Clear the in-flight slot BEFORE the terminal broadcast (same reason as the request and
		// appraisal completion paths): SetItemDetail broadcasts synchronously, so a repaint during
		// the broadcast must see not-in-flight -- otherwise the selected item and any occupant stay
		// stuck rendering "appraising..." with no later repaint to correct them.
		PendingDetailIid = 0;
		PendingDetailEpoch = 0u;
		PendingDetailDeadline = 0.0;
		PendingDetailRequestedAt = 0.0;
		bPendingDetailAwaitingSend = false;
		PendingDetailBaselineGeneration = 0u;

		FAcUiInventoryDetail Detail;
		if (!Model->GetItemDetail(Iid, Detail))
		{
			Detail = FAcUiInventoryDetail{};
			Detail.Iid = Iid;
		}
		Detail.PlayerEpoch = Epoch;
		if (State == EAcUiInventoryDetailState::Failed)
		{
			// A client appraisal timeout: fail ONLY the appraisal channel (preserving any v60
			// data), then recompute the overall State from both channels.
			UAcUiInventoryModel::MarkAppraisalFailed(Detail, ErrorCode);
			UAcUiInventoryModel::RecomputeOverallState(Detail);
		}
		else
		{
			// Stale is an overall-request-lifecycle transition, NOT an appraisal failure: the item
			// or player identity changed under the request. Do NOT route it through
			// MarkAppraisalFailed, which would wrongly clear appraisal presence.
			Detail.State = EAcUiInventoryDetailState::Stale;
		}
		Model->SetItemDetail(Detail);
		return;
	}
	PendingDetailIid = 0;
	PendingDetailEpoch = 0u;
	PendingDetailDeadline = 0.0;
	PendingDetailRequestedAt = 0.0;
	bPendingDetailAwaitingSend = false;
	PendingDetailBaselineGeneration = 0u;
}

static UAcInventoryDomain* FindInventoryDomain(UWorld* World)
{
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge ? Bridge->GetInventoryDomain() : nullptr;
}

static uint64 ParseInventoryConsoleId(const FString& Text)
{
	return FCString::Strtoui64(*Text, nullptr, 0);
}

static FAutoConsoleCommandWithWorldAndArgs GInventoryGiveCmd(
		TEXT("ac.Inventory.Give"),
		TEXT("Live certification: Give to the current selected target. Args: <iid> <quantity> [force_protected] [confirmed]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const int32 Quantity = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 0;
				const bool bForce = Args.Num() > 2 && FCString::Atoi(*Args[2]) != 0;
				const bool bConfirmed = Args.Num() > 3 && FCString::Atoi(*Args[3]) != 0;
				const bool bSubmitted = Inventory != nullptr && Iid != 0u &&
					Inventory->GiveItemToSelectedTarget(
						static_cast<int64>(Iid), Quantity, bForce, bConfirmed);
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_INVENTORY_GIVE submitted=%d iid=0x%08llX quantity=%d force=%d confirmed=%d target=0x%08llX"),
					bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid),
					Quantity, bForce ? 1 : 0, bConfirmed ? 1 : 0,
					static_cast<unsigned long long>(
						Inventory ? Inventory->GetSelectedGiveTargetIid() : 0));
			}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryDropCmd(
		TEXT("ac.Inventory.Drop"),
		TEXT("Live certification: Drop full/partial quantity. Args: <iid> <quantity> [force_protected] [confirmed]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const int32 Quantity = Args.Num() > 1 ? FCString::Atoi(*Args[1]) : 0;
				const bool bForce = Args.Num() > 2 && FCString::Atoi(*Args[2]) != 0;
				const bool bConfirmed = Args.Num() > 3 && FCString::Atoi(*Args[3]) != 0;
				const bool bSubmitted = Inventory != nullptr && Iid != 0u &&
					Inventory->DropItem(
						static_cast<int64>(Iid), Quantity, bForce, bConfirmed);
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_INVENTORY_DROP submitted=%d iid=0x%08llX quantity=%d force=%d confirmed=%d"),
					bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid),
					Quantity, bForce ? 1 : 0, bConfirmed ? 1 : 0);
			}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryProtectCmd(
		TEXT("ac.Inventory.Protect"),
		TEXT("Live certification: set local Protected state. Args: <iid> <0|1>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const bool bProtected = Args.Num() > 1 &&
					FCString::Atoi(*Args[1]) != 0;
				UAcUiInventoryModel* Model =
					Inventory != nullptr ? Inventory->GetModel() : nullptr;
				const bool bChanged = Model != nullptr && Iid != 0u &&
					Model->SetProtected(static_cast<int64>(Iid), bProtected);
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_INVENTORY_PROTECT changed=%d iid=0x%08llX protected=%d"),
					bChanged ? 1 : 0, static_cast<unsigned long long>(Iid),
					bProtected ? 1 : 0);
			}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryTakePreferredCmd(
		TEXT("ac.Inventory.TakePreferred"),
		TEXT("Live certification: preferred Take from the active external container. Args: <iid>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const bool bSubmitted = Inventory != nullptr && Iid != 0u &&
					Inventory->TakeItemPreferred(static_cast<int64>(Iid));
				UE_LOG(LogAcInventory, Display, TEXT("AC_INVENTORY_TAKE_PREFERRED submitted=%d iid=0x%08llX"),
					bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid));
			}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryTakeExactCmd(
		TEXT("ac.Inventory.TakeExact"),
		TEXT("Live certification: exact Take from the active external container. Args: <iid> <container_iid> <ordinal>."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const uint64 ContainerIid = Args.Num() > 1 ? ParseInventoryConsoleId(Args[1]) : 0u;
				const int32 Ordinal = Args.Num() > 2 ? FCString::Atoi(*Args[2]) : -1;
				const bool bSubmitted = Inventory != nullptr && Iid != 0u && ContainerIid != 0u && Ordinal >= 0 &&
					Inventory->TakeItemExact(static_cast<int64>(Iid), static_cast<int64>(ContainerIid), Ordinal);
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_INVENTORY_TAKE_EXACT submitted=%d iid=0x%08llX container=0x%08llX ordinal=%d"),
					bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid),
					static_cast<unsigned long long>(ContainerIid), Ordinal);
			}));

static FAutoConsoleCommandWithWorldAndArgs GInventoryStoreHousingCmd(
		TEXT("ac.Inventory.StoreHousing"),
		TEXT("Live certification: store an owned item in the first free slot of the open container (any but a housing hook) or of one of its packs. Args: <iid> [pack iid]."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda(
			[](const TArray<FString>& Args, UWorld* World)
			{
				UAcInventoryDomain* Inventory = FindInventoryDomain(World);
				const uint64 Iid = Args.Num() > 0 ? ParseInventoryConsoleId(Args[0]) : 0u;
				const uint64 PackIid = Args.Num() > 1 ? ParseInventoryConsoleId(Args[1]) : 0u;
				const bool bSubmitted = Inventory != nullptr && Iid != 0u &&
					Inventory->StoreItemInExternalContainer(static_cast<int64>(Iid), static_cast<int64>(PackIid));
				UE_LOG(LogAcInventory, Display,
					TEXT("AC_INVENTORY_STORE_HOUSING submitted=%d iid=0x%08llX"),
					bSubmitted ? 1 : 0, static_cast<unsigned long long>(Iid));
			}));

static FAutoConsoleCommandWithWorld GInventoryShowCmd(
		TEXT("ac.Inventory.Show"),
		TEXT("Live certification: show the inventory and active external-container windows."),
		FConsoleCommandWithWorldDelegate::CreateLambda(
			[](UWorld* World)
			{
				if (UAcInventoryDomain* Inventory = FindInventoryDomain(World))
				{
					Inventory->SetInventoryVisible(true);
				}
			}));
