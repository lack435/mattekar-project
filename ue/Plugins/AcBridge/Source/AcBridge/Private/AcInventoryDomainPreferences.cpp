// ============================================================================
// Inventory presentation preferences: per-view sort, filter, list style and icon size, the
// view and salvage state, and the per-character preference scope (issue #525)
// ============================================================================

#include "AcInventoryDomain.h"
#include "AcCraftingDomain.h"

#include "AcLocalSettingsScope.h"

#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcInventoryHelpers.h"
#include "AcInventoryWidget.h"
#include "AcInventoryWidgetParts.h"
#include "AcUiInventoryModel.h"
#include "AcUiWindowManager.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Json.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

static int32 InventoryViewIndex(EAcInventoryView View)
{
	return FMath::Clamp(static_cast<int32>(View), 0, 2);
}

/**
 * ADR 0017 section 10 (amended 2026-09-27): the icon sizes became Small 32, Medium 48 and Large 64,
 * and the file says so with a root "icon_scale" of 2. A file without it is an older build's, whose
 * sizes were 48, 62 and 78: its Small and Medium read as the new Medium (the new default), its Large
 * as the new Large. Anything else snaps to the nearest step.
 */
static constexpr int32 InventoryIconScale = 2;

static int32 LoadedInventoryIconSize(int32 Saved, bool bCurrentScale)
{
	if (!bCurrentScale)
	{
		if (Saved == 48 || Saved == 62)
		{
			return AcInventoryWidgetParts::IconSteps[1];
		}
		if (Saved == 78)
		{
			return AcInventoryWidgetParts::IconSteps[2];
		}
	}
	return AcInventoryWidgetParts::SnapIconSize(Saved);
}

static FString InventoryPreferencesPath(const FString& Scope)
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Inventory"), Scope,
		TEXT("presentation-v1.json"));
}

EAcInventorySort UAcInventoryDomain::GetViewSort(EAcInventoryView View) const
{
	return ViewSorts[InventoryViewIndex(View)];
}

EAcInventoryFilter UAcInventoryDomain::GetViewFilter(EAcInventoryView View) const
{
	return ViewFilters[InventoryViewIndex(View)];
}

bool UAcInventoryDomain::GetViewListStyle(EAcInventoryView View) const
{
	return ViewListStyles[InventoryViewIndex(View)];
}

int32 UAcInventoryDomain::GetViewIconSize(EAcInventoryView View) const
{
	return ViewIconSizes[InventoryViewIndex(View)];
}

void UAcInventoryDomain::BindLayoutWindowManager(UAcUiWindowManager* WindowManager)
{
	if (UAcUiWindowManager* Previous = LayoutWindowManager.Get())
	{
		Previous->OnLayoutProfilePushed().Remove(LayoutPushedHandle);
	}
	LayoutPushedHandle.Reset();
	LayoutWindowManager = WindowManager;
	if (WindowManager != nullptr)
	{
		LayoutPushedHandle = WindowManager->OnLayoutProfilePushed().AddUObject(
			this, &UAcInventoryDomain::HandleLayoutProfilePushed);
		HandleLayoutProfilePushed();
	}
	else
	{
		ProfileItemIconSize = 0;
		bProfileIconSizeReset = false;
		LastLayoutProfileGid = 0u;
		LastLayoutProfileGeneration = INDEX_NONE;
		NotifyItemIconSizeIfChanged();
	}
}

void UAcInventoryDomain::HandleLayoutProfilePushed()
{
	const UAcUiWindowManager* WindowManager = LayoutWindowManager.Get();
	if (WindowManager == nullptr || !WindowManager->GetLayoutProfiles().IsActive())
	{
		ProfileItemIconSize = 0;
		bProfileIconSizeReset = false;
		LastLayoutProfileGid = 0u;
		LastLayoutProfileGeneration = INDEX_NONE;
		NotifyItemIconSizeIfChanged();
		return;
	}
	const uint32 Gid = WindowManager->GetLayoutProfiles().GetGid();
	const int32 Generation = WindowManager->GetLayoutGeneration();
	const bool bNewCharacter = LastLayoutProfileGid != Gid;
	const bool bSameCharacterGenerationBump = !bNewCharacter && LastLayoutProfileGid != 0u &&
		LastLayoutProfileGeneration != INDEX_NONE && LastLayoutProfileGeneration != Generation;
	LastLayoutProfileGid = Gid;
	LastLayoutProfileGeneration = Generation;

	FString OptionValue;
	int32 ParsedSize = 0;
	if (WindowManager->GetPanelOption(TEXT("Inventory"), AcInventoryWidgetParts::IconSizeOptionKey, OptionValue) &&
		AcInventoryWidgetParts::TryParseIconSizeOption(OptionValue, ParsedSize))
	{
		ProfileItemIconSize = ParsedSize;
		bProfileIconSizeReset = false;
	}
	else
	{
		ProfileItemIconSize = 0;
		if (bSameCharacterGenerationBump)
		{
			bProfileIconSizeReset = true;
		}
		else if (bNewCharacter)
		{
			bProfileIconSizeReset = false;
		}
	}
	NotifyItemIconSizeIfChanged();
}

int32 UAcInventoryDomain::GetItemIconSize() const
{
	if (ToolingItemIconSize > 0)
	{
		return ToolingItemIconSize;
	}
	if (ProfileItemIconSize > 0)
	{
		return ProfileItemIconSize;
	}
	if (bProfileIconSizeReset)
	{
		return AcInventoryWidgetParts::DefaultIconSize;
	}
	return ViewIconSizes[bOneBag ? 1 : 0];
}

void UAcInventoryDomain::SetItemIconSize(int32 Size)
{
	const int32 Snapped = AcInventoryWidgetParts::SnapIconSize(Size);
	ToolingItemIconSize = 0;
	UAcUiWindowManager* WindowManager = LayoutWindowManager.Get();
	if (WindowManager != nullptr && WindowManager->GetLayoutProfiles().IsActive())
	{
		WindowManager->RecordPanelOption(TEXT("Inventory"), AcInventoryWidgetParts::IconSizeOptionKey,
			AcInventoryWidgetParts::IconSizeOptionValue(Snapped));
		ProfileItemIconSize = Snapped;
		bProfileIconSizeReset = false;
		// Clear any legacy non-default icon size from presentation-v1.json once the layout profile carries it,
		// so choosing Medium or later reverting to the account default never falls back to a stale legacy value.
		// Skip while an Edit HUD session is open so Cancel can still restore an unmigrated legacy size.
		if (!FAcUiToolingLayoutScope::IsActive() &&
			!WindowManager->GetLayoutProfiles().IsEditSessionOpen() &&
			(ViewIconSizes[0] != AcInventoryWidgetParts::DefaultIconSize ||
			 ViewIconSizes[1] != AcInventoryWidgetParts::DefaultIconSize ||
			 ViewIconSizes[2] != AcInventoryWidgetParts::DefaultIconSize))
		{
			ViewIconSizes[0] = ViewIconSizes[1] = ViewIconSizes[2] = AcInventoryWidgetParts::DefaultIconSize;
			SavePresentationPreferences();
		}
	}
	else
	{
		ViewIconSizes[0] = ViewIconSizes[1] = ViewIconSizes[2] = Snapped;
		if (!FAcUiToolingLayoutScope::IsActive())
		{
			SavePresentationPreferences();
		}
	}
	NotifyItemIconSizeIfChanged();
}

int32 UAcInventoryDomain::SetToolingItemIconSize(int32 Index)
{
	ToolingItemIconSize = Index >= 0 && Index < UE_ARRAY_COUNT(AcInventoryWidgetParts::IconSteps)
		? AcInventoryWidgetParts::IconSteps[Index] : 0;
	NotifyItemIconSizeIfChanged();
	return GetItemIconSize();
}

void UAcInventoryDomain::NotifyItemIconSizeIfChanged()
{
	const int32 Current = GetItemIconSize();
	if (Current == LastBroadcastItemIconSize)
	{
		return;
	}
	LastBroadcastItemIconSize = Current;
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->RefreshPresentationPreferences();
	}
	ItemIconSizeChanged.Broadcast();
}

void UAcInventoryDomain::SetViewPreferences(EAcInventoryView View, EAcInventorySort Sort,
	EAcInventoryFilter Filter, bool bListStyle, int32 IconSize)
{
	const int32 Index = InventoryViewIndex(View);
	ViewSorts[Index] = Sort;
	ViewFilters[Index] = Filter;
	ViewListStyles[Index] = bListStyle;
	ViewIconSizes[Index] = AcInventoryWidgetParts::SnapIconSize(IconSize);
	SavePresentationPreferences();
	NotifyItemIconSizeIfChanged();
}

void UAcInventoryDomain::SetSelectedView(EAcInventoryView View)
{
	SelectedView = static_cast<EAcInventoryView>(InventoryViewIndex(View));
	SavePresentationPreferences();
}

void UAcInventoryDomain::SetOneBag(bool bInOneBag)
{
	bOneBag = bInOneBag;
	SavePresentationPreferences();
	NotifyItemIconSizeIfChanged();
}

void UAcInventoryDomain::SetEquipmentOpen(bool bInEquipmentOpen)
{
	bEquipmentOpen = bInEquipmentOpen;
	SavePresentationPreferences();
}

void UAcInventoryDomain::SetDollSlotsShown(bool bInDollSlotsShown)
{
	bDollSlotsShown = bInDollSlotsShown;
	SavePresentationPreferences();
}

void UAcInventoryDomain::SetSalvageSource(UAcCraftingDomain* InSource)
{
	SalvageSource = InSource;
}

UAcCraftingDomain* UAcInventoryDomain::GetSalvageSource() const
{
	return SalvageSource.Get();
}

void UAcInventoryDomain::SetSalvageDimOtherMaterials(bool bInDim)
{
	bSalvageDimOtherMaterials = bInDim;
	SavePresentationPreferences();
}

void UAcInventoryDomain::SetSalvageDimUnsalvageable(bool bInDim)
{
	bSalvageDimUnsalvageable = bInDim;
	SavePresentationPreferences();
}

void UAcInventoryDomain::ResetPresentationPreferencesToDefaults()
{
	ViewSorts[0] = EAcInventorySort::Physical;
	ViewSorts[1] = EAcInventorySort::Manual;
	ViewSorts[2] = EAcInventorySort::Physical;
	ViewFilters[0] = ViewFilters[1] = ViewFilters[2] = EAcInventoryFilter::All;
	ViewListStyles[0] = false;
	ViewListStyles[1] = false;
	ViewListStyles[2] = true;
	ViewIconSizes[0] = ViewIconSizes[1] = ViewIconSizes[2] = AcInventoryWidgetParts::DefaultIconSize;
	SelectedView = EAcInventoryView::PhysicalBags;
	bOneBag = false;
	bEquipmentOpen = true;
	bDollSlotsShown = false;
	bSalvageDimOtherMaterials = true;
	bSalvageDimUnsalvageable = true;
}

void UAcInventoryDomain::DeactivatePresentationPreferenceScope()
{
	if (ActivePresentationPlayerGuid == 0u && !bPreferencesWritable &&
		!bPresentationSaveDeferred)
	{
		return;
	}
	if (bPresentationSaveDeferred)
	{
		UE_LOG(LogAcInventory, Log,
			TEXT("Inventory: discarded a deferred presentation save while player identity changed"));
	}
	ActivePresentationPlayerGuid = 0u;
	PresentationScopeWriterPid = 0u;
	PresentationScope.Reset();
	bPreferencesWritable = false;
	bPresentationPreferencesLoadFailed = false;
	bPresentationSaveDeferred = false;
	NextPresentationScopeResolveSeconds = 0.0;
	ToolingItemIconSize = 0;
	ProfileItemIconSize = 0;
	bProfileIconSizeReset = false;
	LastLayoutProfileGid = 0u;
	LastLayoutProfileGeneration = INDEX_NONE;
	ResetPresentationPreferencesToDefaults();
	NotifyItemIconSizeIfChanged();
}

void UAcInventoryDomain::RefreshPresentationPreferenceScope(
	double NowSeconds, uint32 PlayerGuid)
{
	if (NowSeconds < NextPresentationScopeResolveSeconds)
	{
		return;
	}
	NextPresentationScopeResolveSeconds = NowSeconds + 1.0;

	uint32 WriterPid = 0u;
	FAcBridgeReader* Reader = Subsystem != nullptr ? Subsystem->GetReader() : nullptr;
	if (Reader != nullptr)
	{
		Reader->GetWriterPid(WriterPid);
	}
	const FAcLocalInventoryScope Resolved =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, PlayerGuid);
	if (!Resolved.bWritable)
	{
		bPreferencesWritable = false;
		if (Resolved.Diagnostic != LastPresentationScopeDiagnostic)
		{
			LastPresentationScopeDiagnostic = Resolved.Diagnostic;
			UE_LOG(LogAcInventory, Log, TEXT("Inventory preference scope pending: %s"),
				*Resolved.Diagnostic);
		}
		return;
	}
	if (Resolved.Diagnostic != LastPresentationScopeDiagnostic &&
		Resolved.Diagnostic.Contains(TEXT("fallback")))
	{
		UE_LOG(LogAcInventory, Log, TEXT("Inventory preference scope: %s"),
			*Resolved.Diagnostic);
	}
	LastPresentationScopeDiagnostic = Resolved.Diagnostic;

	if (Resolved.Token == PresentationScope)
	{
		PresentationScopeWriterPid = WriterPid;
		bPreferencesWritable = !bPresentationPreferencesLoadFailed;
		if (bPreferencesWritable && bPresentationSaveDeferred)
		{
			bPresentationSaveDeferred = false;
			SavePresentationPreferences();
		}
		return;
	}

	if (bPresentationSaveDeferred)
	{
		UE_LOG(LogAcInventory, Log,
			TEXT("Inventory: discarded a deferred presentation save because the character scope changed"));
	}
	bPresentationSaveDeferred = false;
	PresentationScope = Resolved.Token;
	PresentationScopeWriterPid = WriterPid;
	bPreferencesWritable = true;
	bPresentationPreferencesLoadFailed = false;
	ResetPresentationPreferencesToDefaults();
	LoadPresentationPreferences();
	NotifyItemIconSizeIfChanged();
	if (InventoryWidget != nullptr)
	{
		InventoryWidget->RefreshPresentationPreferences();
	}
	UE_LOG(LogAcInventory, Log, TEXT("Inventory: loaded character presentation scope %s (%s)"),
		*PresentationScope, *Resolved.Diagnostic);
}

void UAcInventoryDomain::LoadPresentationPreferences()
{
	const FString Path = InventoryPreferencesPath(PresentationScope);
	FString Text;
	if (!FPaths::FileExists(Path)) return;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		bPreferencesWritable = false;
		bPresentationPreferencesLoadFailed = true;
		UE_LOG(LogAcInventory, Warning, TEXT("Inventory: could not read presentation state; preserving %s"), *Path);
		return;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Views = nullptr;
	int32 Selected = 0;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() ||
		!Root->TryGetStringField(TEXT("schema"), Schema) ||
		Schema != TEXT("mattekar.inventory.presentation.v1") ||
		!Root->TryGetNumberField(TEXT("selected_view"), Selected) || Selected < 0 || Selected > 2 ||
		!Root->TryGetArrayField(TEXT("views"), Views) || Views == nullptr || Views->Num() != 3 ||
		// A newer build's icon sizes are not ours to guess at.
		(Root->HasField(TEXT("icon_scale")) && Root->GetNumberField(TEXT("icon_scale")) > InventoryIconScale))
	{
		bPreferencesWritable = false;
		bPresentationPreferencesLoadFailed = true;
		UE_LOG(LogAcInventory, Warning,
			TEXT("Inventory: malformed or newer presentation state; preserving %s and using safe defaults"),
			*Path);
		return;
	}
	EAcInventorySort LoadedSorts[3];
	EAcInventoryFilter LoadedFilters[3];
	bool LoadedListStyles[3];
	int32 LoadedIconSizes[3];
	for (int32 Index = 0; Index < 3; ++Index)
	{
		const TSharedPtr<FJsonObject> Object = (*Views)[Index]->AsObject();
		int32 Sort = 0;
		int32 Filter = 0;
		bool bList = false;
		int32 IconSize = 0;
		if (!Object.IsValid() || !Object->TryGetNumberField(TEXT("sort"), Sort) ||
			!Object->TryGetNumberField(TEXT("filter"), Filter) ||
			!Object->TryGetBoolField(TEXT("list"), bList) ||
			!Object->TryGetNumberField(TEXT("icon_size"), IconSize) ||
			Sort < 0 || Sort > 5 || IconSize < 32 || IconSize > 96 ||
			Filter < 0 || Filter > 3)
		{
			bPreferencesWritable = false;
			bPresentationPreferencesLoadFailed = true;
			UE_LOG(LogAcInventory, Warning,
				TEXT("Inventory: invalid presentation entry; preserving %s and using safe defaults"), *Path);
			return;
		}
		LoadedSorts[Index] = static_cast<EAcInventorySort>(Sort);
		LoadedFilters[Index] = static_cast<EAcInventoryFilter>(Filter);
		LoadedListStyles[Index] = bList;
		LoadedIconSizes[Index] = IconSize;
	}
	int32 IconScale = 0;
	const bool bCurrentIconScale = Root->TryGetNumberField(TEXT("icon_scale"), IconScale) &&
		IconScale == InventoryIconScale;
	SelectedView = static_cast<EAcInventoryView>(Selected);
	// Added with P3-14 (the one-bag view became a setting): a file from before it has no
	// field, and its saved one-bag view is the setting.
	bool bLoadedOneBag = false;
	bOneBag = Root->TryGetBoolField(TEXT("one_bag"), bLoadedOneBag)
		? bLoadedOneBag : SelectedView == EAcInventoryView::OneBag;
	// Added with P3-20c (the paper-doll band): a file from before it has no field, and the band is open.
	bool bLoadedEquipmentOpen = true;
	bEquipmentOpen = Root->TryGetBoolField(TEXT("equipment_open"), bLoadedEquipmentOpen) ? bLoadedEquipmentOpen : true;
	// Added with #2914 (retail's Slots option on the doll): a file from before it has no field, and the doll shows
	// its figure (retail's default).
	bool bLoadedDollSlots = false;
	bDollSlotsShown = Root->TryGetBoolField(TEXT("doll_slots"), bLoadedDollSlots) && bLoadedDollSlots;
	// Added with P3-23 (the salvage window's options): a file from before them has neither, and both are on.
	bool bLoadedDim = true;
	bSalvageDimOtherMaterials = Root->TryGetBoolField(TEXT("salvage_dim_other_materials"), bLoadedDim) ? bLoadedDim : true;
	bLoadedDim = true;
	bSalvageDimUnsalvageable = Root->TryGetBoolField(TEXT("salvage_dim_unsalvageable"), bLoadedDim) ? bLoadedDim : true;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		ViewSorts[Index] = LoadedSorts[Index];
		ViewFilters[Index] = LoadedFilters[Index];
		ViewListStyles[Index] = LoadedListStyles[Index];
		ViewIconSizes[Index] = LoadedInventoryIconSize(LoadedIconSizes[Index], bCurrentIconScale);
	}
}

void UAcInventoryDomain::SavePresentationPreferences()
{
	if (!bPreferencesWritable) return;
	if (PresentationScopeWriterPid != 0u)
	{
		uint32 CurrentWriterPid = 0u;
		FAcBridgeReader* Reader = Subsystem != nullptr ? Subsystem->GetReader() : nullptr;
		if (Reader == nullptr || !Reader->GetWriterPid(CurrentWriterPid) ||
			CurrentWriterPid != PresentationScopeWriterPid)
		{
			bPreferencesWritable = false;
			NextPresentationScopeResolveSeconds = 0.0;
			if (!bPresentationSaveDeferred)
			{
				UE_LOG(LogAcInventory, Log,
					TEXT("Inventory: deferred presentation save while the live writer changes"));
			}
			bPresentationSaveDeferred = true;
			return;
		}
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("schema"), TEXT("mattekar.inventory.presentation.v1"));
	Root->SetStringField(TEXT("identity_policy"),
		PresentationScope.StartsWith(TEXT("v2-"))
			? TEXT("authoritative_player_v2") : TEXT("epoch_only"));
	Root->SetNumberField(TEXT("selected_view"), static_cast<int32>(SelectedView));
	Root->SetBoolField(TEXT("one_bag"), bOneBag);
	Root->SetBoolField(TEXT("equipment_open"), bEquipmentOpen);
	Root->SetBoolField(TEXT("doll_slots"), bDollSlotsShown);
	Root->SetBoolField(TEXT("salvage_dim_other_materials"), bSalvageDimOtherMaterials);
	Root->SetBoolField(TEXT("salvage_dim_unsalvageable"), bSalvageDimUnsalvageable);
	Root->SetNumberField(TEXT("icon_scale"), InventoryIconScale);
	TArray<TSharedPtr<FJsonValue>> Views;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetNumberField(TEXT("sort"), static_cast<int32>(ViewSorts[Index]));
		Object->SetNumberField(TEXT("filter"), static_cast<int32>(ViewFilters[Index]));
		Object->SetBoolField(TEXT("list"), ViewListStyles[Index]);
		Object->SetNumberField(TEXT("icon_size"), ViewIconSizes[Index]);
		Views.Add(MakeShared<FJsonValueObject>(Object));
	}
	Root->SetArrayField(TEXT("views"), Views);
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	if (!FJsonSerializer::Serialize(Root, Writer)) return;
	const FString Path = InventoryPreferencesPath(PresentationScope);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	PlatformFile.CreateDirectoryTree(*FPaths::GetPath(Path));
	const FString Temporary = Path + TEXT(".tmp");
	if (!FFileHelper::SaveStringToFile(Text, *Temporary) ||
		!IFileManager::Get().Move(*Path, *Temporary, true, true))
	{
		UE_LOG(LogAcInventory, Warning, TEXT("Inventory: could not save presentation state: %s"), *Path);
		return;
	}
	bPresentationSaveDeferred = false;
}

#if WITH_DEV_AUTOMATION_TESTS
void UAcInventoryDomain::ConfigurePresentationScopeForTesting(
	const FString& Scope, uint32 WriterPid)
{
	PresentationScope = Scope;
	PresentationScopeWriterPid = WriterPid;
	bPreferencesWritable = AcLocalSettingsScope::IsValidInventoryToken(Scope);
	bPresentationPreferencesLoadFailed = false;
	bPresentationSaveDeferred = false;
	ResetPresentationPreferencesToDefaults();
	if (bPreferencesWritable)
	{
		LoadPresentationPreferences();
	}
	NotifyItemIconSizeIfChanged();
}
#endif
