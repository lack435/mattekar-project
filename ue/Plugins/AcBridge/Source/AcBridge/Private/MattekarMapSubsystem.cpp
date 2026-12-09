#include "MattekarMapSubsystem.h"
#include "AcRuntimeTexture.h"

#include "AcDungeonMapService.h"
#include "AcMapAtlas.h"
#include "AcBridgeLog.h"
#include "AcInstalledWorldMap.h"
#include "AcLocalSettingsScope.h"
#include "AcWorldSet.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Async/TaskGraphInterfaces.h"
#include "AcMapModel.h"
#include "AcMapCoordinates.h"
#include "AcMapInteraction.h"
#include "AcMapLabels.h"
#include "AcMapWindow.h"
#include "AcUiWindowManager.h"
#include "MattekarMapRuntime.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarPlayerSettings.h"
#include "MattekarSettingsSubsystem.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "PixelFormat.h"

// The Map's options in MattekarUser.ini (machine-wide, the player's UI settings).
static const TCHAR* const GMapOptionsSection = TEXT("Mattekar.Map");
static const TCHAR* const GMapOptionsVersionKey = TEXT("Version");
static const TCHAR* const GMapClickZoomsInKey = TEXT("ClickZoomsIn");
static constexpr int32 GMapOptionsVersion = 1;

struct FMattekarMapAsyncState
{
	FCriticalSection Mutex;
	TArray<FGraphEventRef> Callbacks;
};

namespace
{
	constexpr int32 CacheTargetTiles = 256;
	constexpr int32 MaximumPendingTiles = 8;

	// Levels a cluster activation zooms in by, enough to split most groups apart.
	constexpr int32 ClusterZoomStep = 3;

	// The level a click on a region's name zooms to: the closest overview, where no region is named
	// and the region's towns and landmarks take over (#2592).
	constexpr int32 RegionZoomLevel = 4;


	TAutoConsoleVariable<FString> CVarMapPackPath(
		TEXT("mattekar.Map.PackPath"), TEXT(""),
		TEXT("Optional absolute ADR 0026 ACMP path. Empty uses map/active under the executable."),
		ECVF_Default);

	void PruneMapCallbacks(const TSharedPtr<FMattekarMapAsyncState, ESPMode::ThreadSafe>& State)
	{
		if (!State) return;
		FScopeLock Lock(&State->Mutex);
		State->Callbacks.RemoveAll([](const FGraphEventRef& Event)
		{
			return !Event.IsValid() || Event->IsComplete();
		});
	}

	UMattekarMapSubsystem* FindGameMapForAcceptance()
	{
		if (GEngine == nullptr) return nullptr;
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (World == nullptr || Context.WorldType != EWorldType::Game ||
				World->GetGameInstance() == nullptr) continue;
			if (UMattekarMapSubsystem* Map =
				World->GetGameInstance()->GetSubsystem<UMattekarMapSubsystem>()) return Map;
		}
		return nullptr;
	}

	void RunPackagedMapAcceptance(const TArray<FString>& Args)
	{
		FString Result;
		const FString Phase = Args.IsEmpty() ? FString() : Args[0].ToLower();
		UMattekarMapSubsystem* Map = FindGameMapForAcceptance();
		const bool bAuthorized = FParse::Param(FCommandLine::Get(), TEXT("MattekarMapP5Acceptance"));
		const bool bPassed = bAuthorized && Map != nullptr &&
			Map->RunPackagedMarkerAcceptance(Phase, Result);
		UE_LOG(LogAcUi, Display, TEXT("AC_MAP_P5_PACKAGED %s phase=%s %s"),
			bPassed ? TEXT("PASS") : TEXT("FAIL"), *Phase, *Result);
		// ExecCmds can run during engine initialization. Give Slate one full tick to
		// detach the acceptance window before beginning application teardown.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[bPassed](float)
			{
				FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
				return false;
			}), 0.1f);
	}

	FAutoConsoleCommand MapP5AcceptanceCommand(
		TEXT("ac.MapP5Acceptance"),
		TEXT("Internal packaged ADR 0026 P5 create|verify acceptance probe."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&RunPackagedMapAcceptance));
}

void UMattekarMapSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	bShuttingDown = false;
	AsyncState = MakeShared<FMattekarMapAsyncState, ESPMode::ThreadSafe>();
	WorkCancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	Model = NewObject<UAcMapModel>(this);
	DungeonMaps = NewObject<UAcDungeonMapService>(this);
	DungeonMaps->LoadNames();
	VisiblePoiCategories = {TEXT("city"), TEXT("outpost"), TEXT("portal_hub"),
		TEXT("landmark"), TEXT("region"), TEXT("lifestone"), TEXT("vendor"), TEXT("dungeon"), TEXT("settlement")};
	ActivePoiSource.bUseRetailCatalog = AcWorldSet::IsRetailWorld();
	PoiStore.Load(PoiDiagnostic, ActivePoiSource);
	MarkerStore.Load(MarkerDiagnostic);
	bUserOptionsBound = true;
	LoadOptions();
	RebuildPoiFeatures();
	Reload();
	AccountScopeChangedHandle = AcLocalSettingsScope::OnAccountScopeChanged().AddUObject(
		this, &UMattekarMapSubsystem::HandleAccountScopeChanged);
	WorldSourceChangedHandle = AcWorldSet::OnSourceChanged().AddUObject(
		this, &UMattekarMapSubsystem::HandleWorldSourceChanged);
}

void UMattekarMapSubsystem::HandleAccountScopeChanged()
{
	PoiStore.Load(PoiDiagnostic, ActivePoiSource);
	MarkerStore.Load(MarkerDiagnostic);
	// The seen places are the old account's: saved there, and the next sighting loads the new one's.
	SetAsideSeenPlaces(LastSeenPlacesSaveSeconds);
	RebuildPoiFeatures();
	if (DungeonMaps)
	{
		DungeonMaps->HandleAccountScopeChanged();
	}
}

void UMattekarMapSubsystem::Deinitialize()
{
	AcWorldSet::OnSourceChanged().Remove(WorldSourceChangedHandle);
	AcLocalSettingsScope::OnAccountScopeChanged().Remove(AccountScopeChangedHandle);
	AccountScopeChangedHandle.Reset();
	CloseMap();
	FlushSeenPlaces();
	bShuttingDown = true;
	if (DungeonMaps)
	{
		DungeonMaps->Shutdown();
	}
	++LoadGeneration;
	if (WorkCancellation) WorkCancellation->Store(true);
	PendingTiles.Reset();
	LastTileDiagnostic.Reset();
	for (TFuture<void>& Task : WorkerTasks)
	{
		Task.Wait();
	}
	WorkerTasks.Reset();
	FGraphEventArray Callbacks;
	if (AsyncState)
	{
		FScopeLock Lock(&AsyncState->Mutex);
		Callbacks = MoveTemp(AsyncState->Callbacks);
	}
	FTaskGraphInterface::Get().WaitUntilTasksComplete(Callbacks, ENamedThreads::GameThread);
	AsyncState.Reset();
	WorkCancellation.Reset();
	TileCache.Reset();
	Pack.Reset();
	Model = nullptr;
	Super::Deinitialize();
}

void UMattekarMapSubsystem::RebuildPoiFeatures(bool bClearSelection)
{
	FString PreservedMarkerId;
	if (MarkerStore.Find(PinnedPoiId) != nullptr) PreservedMarkerId = PinnedPoiId;
	else if (MarkerStore.Find(FocusedPoiId) != nullptr) PreservedMarkerId = FocusedPoiId;
	for (int32 Level = 0; Level <= 8; ++Level)
	{
		PoiFeaturesByLevel[Level].Reset();
		PoiFeatureBucketsByLevel[Level].Reset();
		bPoiFeaturesBuilt[Level] = false;
		LargestGridOffsetByLevel[Level] = 0.0;
	}
	if (bClearSelection)
	{
		HoveredPoiId.Reset();
		FocusedPoiId = PreservedMarkerId;
		PinnedPoiId = PreservedMarkerId;
		DraggedMarkerId.Reset();
	}
	if (Model != nullptr) Model->OnChanged.Broadcast();
}

void UMattekarMapSubsystem::QueryPoiFeatures(int32 Level, const FBox2D& Bounds,
	TArray<FMattekarMapPoiFeature>& OutFeatures) const
{
	OutFeatures.Reset();
	Level = AcMapInteraction::TileLevelForZoom(Level);
	EnsurePoiFeatures(Level);
	const int32 TileCount = 1 << (8 - Level);
	const int32 MinX = FMath::Clamp(FMath::FloorToInt(Bounds.Min.X * TileCount),
		0, TileCount - 1);
	const int32 MaxX = FMath::Clamp(FMath::FloorToInt(Bounds.Max.X * TileCount),
		0, TileCount - 1);
	const int32 MinY = FMath::Clamp(FMath::FloorToInt(Bounds.Min.Y * TileCount),
		0, TileCount - 1);
	const int32 MaxY = FMath::Clamp(FMath::FloorToInt(Bounds.Max.Y * TileCount),
		0, TileCount - 1);
	for (int32 Y = MinY; Y <= MaxY; ++Y)
	{
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			if (const TArray<int32>* Indices = PoiFeatureBucketsByLevel[Level].Find(
				Y * TileCount + X))
			{
				for (int32 Index : *Indices)
				{
					const FMattekarMapPoiFeature& Feature = PoiFeaturesByLevel[Level][Index];
					if (Feature.Id != DraggedMarkerId && Bounds.IsInsideOrOn(Feature.Normalized))
					{
						OutFeatures.Add(Feature);
					}
				}
			}
		}
	}
	if (!DraggedMarkerId.IsEmpty() && Bounds.IsInsideOrOn(DraggedMarkerPreview))
	{
		if (const FAcMapMarkerRecord* Record = MarkerStore.Find(DraggedMarkerId))
		{
			FMattekarMapPoiFeature Feature;
			Feature.Id = Record->Id;
			Feature.Category = TEXT("personal_marker");
			Feature.Name = Record->Name;
			Feature.Description = Record->Note;
			Feature.IconKey = Record->IconKey;
			Feature.ColorKey = Record->ColorKey;
			Feature.Normalized = DraggedMarkerPreview;
			Feature.Count = 1;
			Feature.Origin = EAcMapPoiOrigin::Personal;
			OutFeatures.Add(MoveTemp(Feature));
		}
	}
}

bool UMattekarMapSubsystem::FindPoiFeatureAt(int32 Level, FVector2D Normalized,
	double RadiusNormalized, double GridStrength, double PixelNormalized, FMattekarMapPoiFeature& OutFeature) const
{
	Level = AcMapInteraction::TileLevelForZoom(Level);
	if (!FMath::IsFinite(RadiusNormalized) ||
		RadiusNormalized <= 0.0) return false;
	const FMattekarMapPoiFeature* Best = nullptr;
	double BestDistanceSquared = RadiusNormalized * RadiusNormalized;
	TArray<FMattekarMapPoiFeature> Candidates;
	// A symbol's drawn size here, normalized: how far a pin's head stands above its spot.
	const auto ArtSize = [Level, PixelNormalized](bool bGroup)
	{
		return AcMapInteraction::EffectivePoiPixelSize(Level, bGroup) * AcMapInteraction::PoiArtScale * PixelNormalized;
	};
	// Building the level first sizes its grid's reach, which widens the query to a symbol drawn away from its place.
	EnsurePoiFeatures(Level);
	const FVector2D Reach(RadiusNormalized + LargestGridOffsetByLevel[Level] * GridStrength + ArtSize(true));
	QueryPoiFeatures(Level, FBox2D(Normalized - Reach, Normalized + Reach), Candidates);
	for (const FMattekarMapPoiFeature& Feature : Candidates)
	{
		// A region's name is no symbol: the Map hits it across its drawn text, after every pin (#2569).
		if (Feature.Category == TEXT("region"))
		{
			continue;
		}
		const bool bGroup = Feature.Count > 1;
		const double Lift = AcMapAtlas::SymbolLift(bGroup ? FString(TEXT("group")) : Feature.IconKey) * ArtSize(bGroup);
		// North is up in normalized space, so the drawn head is at a larger Y.
		const FVector2D DrawnAt = Feature.Normalized + Feature.GridOffset * GridStrength + FVector2D(0.0, Lift);
		const double DistanceSquared = FVector2D::DistSquared(DrawnAt, Normalized);
		if (DistanceSquared <= BestDistanceSquared)
		{
			Best = &Feature;
			BestDistanceSquared = DistanceSquared;
		}
	}
	if (Best == nullptr) return false;
	OutFeature = *Best;
	return true;
}

void UMattekarMapSubsystem::SetHoveredPoi(const FString& Id)
{
	if (HoveredPoiId == Id) return;
	HoveredPoiId = Id;
	if (Model != nullptr) Model->OnChanged.Broadcast();
}

void UMattekarMapSubsystem::ActivatePoiFeature(const FMattekarMapPoiFeature& Feature)
{
	if (Model == nullptr) return;
	if (Feature.Category == TEXT("region"))
	{
		// A region's name is a way in, not a location (#2592): it flies to the region and zooms in to
		// the closest overview (one level in when a record names it closer still), whatever the
		// click-zoom option, and selects nothing, so no highlight or details stay behind. The hover lets go
		// too: the name is not drawn where the Map is going, and the pointer's next move hovers afresh.
		FocusedPoiId.Reset();
		PinnedPoiId.Reset();
		HoveredPoiId.Reset();
		Model->SetFollowPlayer(false);
		Model->SetCenterNormalized(Feature.Normalized);
		bFlyToRequested = true;
		Model->SetZoomLevel(FMath::Max(AcMapInteraction::MinimumZoomLevel,
			FMath::Min(Model->GetZoomLevel() - 1, RegionZoomLevel)));
		Model->OnChanged.Broadcast();
		return;
	}
	// A cluster flies (animates) to its place and zooms in; it does not pin (it breaks apart on
	// zoom). A single POI pins for its details, and flies and zooms in the same way only while
	// "Zoom in when I click a location" is on.
	FocusedPoiId = Feature.Id;
	PinnedPoiId = Feature.Count > 1 ? FString() : Feature.Id;
	if (Feature.Count <= 1 && !bClickZoomsIn)
	{
		// The option is off: pin it for its details and leave the view (and following) as it is.
		Model->OnChanged.Broadcast();
		return;
	}
	Model->SetFollowPlayer(false);
	Model->SetCenterNormalized(Feature.Normalized);
	bFlyToRequested = true;
	const int32 TargetLevel = FMath::Max(AcMapInteraction::MinimumZoomLevel,
		Model->GetZoomLevel() - ClusterZoomStep);
	Model->SetZoomLevel(TargetLevel);
	// Ensure focus/pin highlight refreshes even when neither center nor zoom actually moved.
	Model->OnChanged.Broadcast();
}

void UMattekarMapSubsystem::SetClickZoomEnabled(bool bEnabled)
{
	if (bClickZoomsIn == bEnabled)
	{
		return;
	}
	bClickZoomsIn = bEnabled;
	if (!IsOptionsWriteBlocked())
	{
		if (FConfigFile* File = GetOptionsConfig())
		{
			File->SetString(GMapOptionsSection, GMapOptionsVersionKey, *FString::FromInt(GMapOptionsVersion));
			File->SetBool(GMapOptionsSection, GMapClickZoomsInKey, bClickZoomsIn);
			FString FlushError;
			if (!bUseTestOptionsConfig && !UMattekarPlayerSettings::FlushUserConfig(FlushError))
			{
				// The option still applies this session; the next change tries the save again.
				UE_LOG(LogAcUi, Warning, TEXT("Map options were not saved: %s"), *FlushError);
			}
		}
	}
	if (Model)
	{
		Model->OnChanged.Broadcast();
	}
}

void UMattekarMapSubsystem::SetOptionsConfigForTesting(FConfigFile* File)
{
	bUseTestOptionsConfig = true;
	TestOptionsConfig = File;
	LoadOptions();
}

FConfigFile* UMattekarMapSubsystem::GetOptionsConfig() const
{
	if (bUseTestOptionsConfig)
	{
		return TestOptionsConfig;
	}
	if (!bUserOptionsBound || !GConfig)
	{
		// Not Initialized (a test's subsystem without its own file): nothing is read or saved.
		return nullptr;
	}
	return GConfig->Find(UMattekarPlayerSettings::GetUserConfigFilename());
}

void UMattekarMapSubsystem::LoadOptions()
{
	bool bValue = true;
	const FConfigFile* File = GetOptionsConfig();
	bClickZoomsIn = !File || !File->GetBool(GMapOptionsSection, GMapClickZoomsInKey, bValue) || bValue;
}

bool UMattekarMapSubsystem::IsDungeonRevealAll() const
{
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings && Settings->GetDungeonMapRevealAll();
}

void UMattekarMapSubsystem::SetDungeonRevealAll(bool bReveal)
{
	UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (!Settings || Settings->GetDungeonMapRevealAll() == bReveal)
	{
		return;
	}
	Settings->SetDungeonMapRevealAll(bReveal);
	if (const UGameInstance* GameInstance = GetGameInstance())
	{
		if (UMattekarSettingsSubsystem* SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>())
		{
			SettingsSubsystem->AdoptDungeonMapRevealAll(bReveal);
		}
	}
	FString Error;
	if (!IsOptionsWriteBlocked() && !bUseTestOptionsConfig && !Settings->SaveValidated(Error))
	{
		// It still applies this session; the next change tries the save again.
		UE_LOG(LogAcUi, Warning, TEXT("Reveal Whole Dungeon Maps was not saved: %s"), *Error);
	}
}

bool UMattekarMapSubsystem::IsOptionsWriteBlocked() const
{
	if (FAcUiToolingLayoutScope::IsActive())
	{
		return true;
	}
	const UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(GetWorld());
	return WindowManager && WindowManager->GetLayoutProfiles().IsSessionReadOnly();
}

void UMattekarMapSubsystem::ClearPoiSelection()
{
	if (FocusedPoiId.IsEmpty() && PinnedPoiId.IsEmpty()) return;
	FocusedPoiId.Reset();
	PinnedPoiId.Reset();
	if (Model != nullptr) Model->OnChanged.Broadcast();
}

bool UMattekarMapSubsystem::ConsumeMapFlyTo()
{
	const bool bRequested = bFlyToRequested;
	bFlyToRequested = false;
	return bRequested;
}

void UMattekarMapSubsystem::SetPoiSearchText(const FString& Search)
{
	const FString Bounded = Search.Left(256).TrimStartAndEnd();
	if (PoiSearchText == Bounded) return;
	PoiSearchText = Bounded;
	RebuildPoiFeatures();
}

void UMattekarMapSubsystem::SetPoiCategoryVisible(const FString& Category, bool bVisible)
{
	if (bVisible == VisiblePoiCategories.Contains(Category)) return;
	if (bVisible) VisiblePoiCategories.Add(Category);
	else VisiblePoiCategories.Remove(Category);
	RebuildPoiFeatures();
}

bool UMattekarMapSubsystem::IsPoiCategoryVisible(const FString& Category) const
{
	return VisiblePoiCategories.Contains(Category);
}

void UMattekarMapSubsystem::SetCanonicalPoisVisible(bool bVisible)
{
	if (bCanonicalPoisVisible == bVisible) return;
	bCanonicalPoisVisible = bVisible;
	RebuildPoiFeatures();
}

void UMattekarMapSubsystem::SetUserPoisVisible(bool bVisible)
{
	if (bUserPoisVisible == bVisible) return;
	bUserPoisVisible = bVisible;
	RebuildPoiFeatures();
}

void UMattekarMapSubsystem::ReloadPois()
{
	const bool bLoaded = PoiStore.ReloadUser(PoiDiagnostic);
	// The result is the Map's own, on its status line in the player's words (#2101); the store's
	// diagnostic, with its path and parser text, stays for ac_map status. The status line reports
	// what was done in the open window, so a reload while the Map is closed (tooling) sets nothing.
	if (IsMapOpen())
	{
		if (!bLoaded)
		{
			SetMarkerPlayerMessage(PoiStore.IsUserWritable()
				? NSLOCTEXT("MattekarMap", "ReloadUnreadable", "Couldn't read your custom locations file.").ToString()
				: NSLOCTEXT("MattekarMap", "ReloadUnavailable", "Couldn't reload your custom locations.").ToString(),
				true);
		}
		else if (const int32 Count = PoiStore.GetUserLocationCount(); Count > 0)
		{
			SetMarkerPlayerMessage(FText::Format(NSLOCTEXT("MattekarMap", "ReloadCount",
				"Reloaded {0} custom {0}|plural(one=location,other=locations)."), FText::AsNumber(Count)).ToString(),
				false);
		}
		else
		{
			SetMarkerPlayerMessage(NSLOCTEXT("MattekarMap", "ReloadNone", "No custom locations to load.").ToString(),
				false);
		}
	}
	RebuildPoiFeatures();
}

bool UMattekarMapSubsystem::ImportPois(const FString& SourcePath, bool bReplace,
	bool bConfirmed, FString& OutDiagnostic)
{
	const bool bResult = PoiStore.ImportUser(SourcePath, bReplace, bConfirmed,
		OutDiagnostic);
	PoiDiagnostic = OutDiagnostic;
	if (bResult) RebuildPoiFeatures();
	else if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

void UMattekarMapSubsystem::SetPersonalMarkersVisible(bool bVisible)
{
	if (bPersonalMarkersVisible == bVisible) return;
	bPersonalMarkersVisible = bVisible;
	RebuildPoiFeatures();
}

FString UMattekarMapSubsystem::SelectedPersonalMarkerId() const
{
	for (const FString* Id : {&PinnedPoiId, &FocusedPoiId, &HoveredPoiId})
	{
		if (!Id->IsEmpty() && MarkerStore.Find(*Id) != nullptr) return *Id;
	}
	return FString();
}

bool UMattekarMapSubsystem::GetSelectedPersonalMarker(FAcMapMarkerRecord& OutRecord) const
{
	const FString Id = SelectedPersonalMarkerId();
	if (const FAcMapMarkerRecord* Record = MarkerStore.Find(Id))
	{
		OutRecord = *Record;
		return true;
	}
	return false;
}

bool UMattekarMapSubsystem::GetEditedPersonalMarker(FAcMapMarkerRecord& OutRecord) const
{
	for (const FString* Id : {&PinnedPoiId, &FocusedPoiId})
	{
		if (const FAcMapMarkerRecord* Record = Id->IsEmpty() ? nullptr : MarkerStore.Find(*Id))
		{
			OutRecord = *Record;
			return true;
		}
	}
	return false;
}

bool UMattekarMapSubsystem::GetPersonalMarker(const FString& Id,
	FAcMapMarkerRecord& OutRecord) const
{
	if (const FAcMapMarkerRecord* Record = MarkerStore.Find(Id))
	{
		OutRecord = *Record;
		return true;
	}
	return false;
}

bool UMattekarMapSubsystem::ResolvePreferredMarkerPosition(FVector2D& OutNormalized) const
{
	if (Model == nullptr || !Model->IsReady()) return false;
	if (IsMapOpen() && bPresentationAllowed && Model->HasCursorCoordinates() &&
		AcMapCoordinates::ToNormalized(
		Model->GetCursorCoordinateEastWest(), Model->GetCursorCoordinateNorthSouth(),
		OutNormalized)) return true;
	const int32 PoiLevel = AcMapInteraction::TileLevelForZoom(Model->GetZoomLevel());
	EnsurePoiFeatures(PoiLevel);
	if (!FocusedPoiId.IsEmpty())
	{
		if (const FMattekarMapPoiFeature* Feature = PoiFeaturesByLevel[PoiLevel].FindByPredicate(
			[this](const FMattekarMapPoiFeature& Value) { return Value.Id == FocusedPoiId; }))
		{
			OutNormalized = Feature->Normalized;
			return true;
		}
	}
	OutNormalized = Model->GetCenterNormalized();
	return OutNormalized.X >= 0.0 && OutNormalized.X <= 1.0 &&
		OutNormalized.Y >= 0.0 && OutNormalized.Y <= 1.0;
}

bool UMattekarMapSubsystem::CreatePersonalMarkerAtPreferredPosition(const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey,
	FString& OutDiagnostic)
{
	FVector2D Normalized;
	double EastWest = 0.0;
	double NorthSouth = 0.0;
	if (!ResolvePreferredMarkerPosition(Normalized) ||
		!AcMapCoordinates::FromNormalized(Normalized, EastWest, NorthSouth))
	{
		OutDiagnostic = TEXT("Personal marker placement rejected: map position is unavailable");
		MarkerDiagnostic = OutDiagnostic;
		SetMarkerPlayerMessage(TEXT("Choose a location on the map first."), true);
		if (Model != nullptr) Model->OnChanged.Broadcast();
		return false;
	}
	FString Id;
	return CreatePersonalMarkerAtCoordinates(EastWest, NorthSouth,
		Name.IsEmpty() ? TEXT("Marker") : Name, Note,
		IconKey.IsEmpty() ? TEXT("pin") : IconKey,
		ColorKey.IsEmpty() ? TEXT("gold") : ColorKey, Id, OutDiagnostic);
}

bool UMattekarMapSubsystem::CreatePersonalMarkerAtCoordinates(double EastWest,
	double NorthSouth, const FString& Name, const FString& Note,
	const FString& IconKey, const FString& ColorKey, FString& OutId,
	FString& OutDiagnostic)
{
	FVector2D Normalized;
	if (!AcMapCoordinates::IsWithinContentExtent(EastWest, NorthSouth) ||
		!AcMapCoordinates::ToNormalized(EastWest, NorthSouth, Normalized))
	{
		OutDiagnostic = TEXT("Personal marker placement rejected: position is outside the world");
		MarkerDiagnostic = OutDiagnostic;
		SetMarkerPlayerMessage(TEXT("That location is outside the map."), true);
		if (Model != nullptr) Model->OnChanged.Broadcast();
		return false;
	}
	FString Id;
	const bool bResult = MarkerStore.Create(EastWest, NorthSouth,
		Name, Note, IconKey, ColorKey, Id, OutDiagnostic);
	MarkerDiagnostic = OutDiagnostic;
	SetMarkerPlayerMessage(bResult ? TEXT("Marker added.") : TEXT("Couldn't add the marker."), !bResult);
	if (bResult)
	{
		RebuildPoiFeatures(false);
		FocusedPoiId = Id;
		PinnedPoiId = Id;
		HoveredPoiId = Id;
		OutId = Id;
	}
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

bool UMattekarMapSubsystem::UpdateSelectedPersonalMarker(const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey,
	FString& OutDiagnostic)
{
	const FString Id = SelectedPersonalMarkerId();
	return UpdatePersonalMarker(Id, Name, Note, IconKey, ColorKey, OutDiagnostic);
}

bool UMattekarMapSubsystem::UpdatePersonalMarker(const FString& Id, const FString& Name,
	const FString& Note, const FString& IconKey, const FString& ColorKey,
	FString& OutDiagnostic)
{
	const bool bResult = MarkerStore.Update(Id, Name, Note, IconKey, ColorKey, OutDiagnostic);
	MarkerDiagnostic = OutDiagnostic;
	SetMarkerPlayerMessage(bResult ? TEXT("Marker saved.") : TEXT("Couldn't save the marker."), !bResult);
	if (bResult) RebuildPoiFeatures(false);
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

bool UMattekarMapSubsystem::DeletePersonalMarker(const FString& Id,
	FString& OutDiagnostic)
{
	const bool bResult = MarkerStore.Delete(Id, OutDiagnostic);
	MarkerDiagnostic = OutDiagnostic;
	SetMarkerPlayerMessage(bResult ? TEXT("Marker deleted.") : TEXT("Couldn't delete the marker."), !bResult);
	if (bResult)
	{
		if (FocusedPoiId == Id) FocusedPoiId.Reset();
		if (HoveredPoiId == Id) HoveredPoiId.Reset();
		if (PinnedPoiId == Id) PinnedPoiId.Reset();
		RebuildPoiFeatures(false);
	}
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

bool UMattekarMapSubsystem::BeginPersonalMarkerDrag(const FMattekarMapPoiFeature& Feature, const FVector2D& GrabbedAt)
{
	if (Feature.Count != 1 || Feature.Origin != EAcMapPoiOrigin::Personal ||
		MarkerStore.Find(Feature.Id) == nullptr) return false;
	DraggedMarkerId = Feature.Id;
	// A marker is never moved by the symbol grid, so it is drawn on its spot; only a place the preview took is ever
	// committed (FinishPersonalMarkerDrag).
	DraggedMarkerPreview = Feature.Normalized;
	DraggedMarkerGrabOffset = Feature.Normalized - GrabbedAt;
	bDraggedMarkerPreviewed = false;
	FocusedPoiId = Feature.Id;
	PinnedPoiId = Feature.Id;
	return true;
}

void UMattekarMapSubsystem::PreviewPersonalMarkerDrag(FVector2D Normalized)
{
	Normalized += DraggedMarkerGrabOffset;
	if (DraggedMarkerId.IsEmpty() || Normalized.X < 0.0 || Normalized.X > 1.0 ||
		Normalized.Y < 0.0 || Normalized.Y > 1.0) return;
	DraggedMarkerPreview = Normalized;
	bDraggedMarkerPreviewed = true;
	if (Model != nullptr) Model->OnChanged.Broadcast();
}

bool UMattekarMapSubsystem::FinishPersonalMarkerDrag(bool bCommit, FString& OutDiagnostic)
{
	if (DraggedMarkerId.IsEmpty()) return false;
	const FString Id = DraggedMarkerId;
	const FVector2D Position = DraggedMarkerPreview;
	// A drag whose pointer never reached the world (it left the map) moves nothing, rather than commit its start,
	// which is the grid's drawn place, not the marker's.
	bCommit = bCommit && bDraggedMarkerPreviewed;
	DraggedMarkerId.Reset();
	bDraggedMarkerPreviewed = false;
	bool bResult = true;
	if (bCommit)
	{
		bResult = MarkerStore.Move(Id, Position, OutDiagnostic);
		MarkerDiagnostic = OutDiagnostic;
		SetMarkerPlayerMessage(bResult ? TEXT("Marker moved.") : TEXT("Couldn't move the marker."), !bResult);
		if (bResult) RebuildPoiFeatures(false);
	}
	else
	{
		OutDiagnostic = TEXT("Personal marker move canceled");
	}
	if (Model != nullptr) Model->OnChanged.Broadcast();
	return bResult;
}

int32 UMattekarMapSubsystem::GetPoiFeatureCount(int32 Level) const
{
	Level = AcMapInteraction::TileLevelForZoom(Level);
	EnsurePoiFeatures(Level);
	return PoiFeaturesByLevel[Level].Num();
}

/** "{Name} - {Kind} - 12.3N, 45.6E[ - {Extra}]": what the Map says about a location or marker. */
static FString FormatMapPoiDetails(const FString& Name, const FText& Kind, double NorthSouth, double EastWest,
	const FString& Extra)
{
	return FString::Printf(TEXT("%s - %s - %.1f%c, %.1f%c%s%s"), *Name, *Kind.ToString(),
		FMath::Abs(NorthSouth), NorthSouth >= 0.0 ? 'N' : 'S', FMath::Abs(EastWest), EastWest >= 0.0 ? 'E' : 'W',
		Extra.IsEmpty() ? TEXT("") : TEXT(" - "), *Extra);
}

// A marker's note shows at most this many of its lines, and this many characters, then "...".
static constexpr int32 GMapNoteMaxLines = 3;
static constexpr int32 GMapNoteMaxChars = 200;

/** A marker's note as the details box shows it: its first 3 lines or 200 characters, whichever ends first. */
static FString ShortenMapMarkerNote(const FString& Note)
{
	FString Text = Note.Replace(TEXT("\r\n"), TEXT("\n")).Replace(TEXT("\r"), TEXT("\n")).TrimStartAndEnd();
	bool bShortened = false;
	int32 LineEnd = INDEX_NONE;
	for (int32 Line = 0, From = 0; Line < GMapNoteMaxLines; ++Line)
	{
		LineEnd = Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, From);
		if (LineEnd == INDEX_NONE)
		{
			break;
		}
		From = LineEnd + 1;
	}
	if (LineEnd != INDEX_NONE)
	{
		Text.LeftInline(LineEnd);
		bShortened = true;
	}
	if (Text.Len() > GMapNoteMaxChars)
	{
		Text.LeftInline(GMapNoteMaxChars);
		bShortened = true;
	}
	if (bShortened)
	{
		Text.TrimEndInline();
		Text += TEXT("...");
	}
	return Text;
}

FString UMattekarMapSubsystem::GetPoiDetails() const
{
	if (Model == nullptr) return FString();
	const int32 PoiLevel = AcMapInteraction::TileLevelForZoom(Model->GetZoomLevel());
	// The hovered location or marker, else the pinned one, else the focused one.
	for (const FString* Candidate : {&HoveredPoiId, &PinnedPoiId, &FocusedPoiId})
	{
		const FString& Id = *Candidate;
		if (Id.IsEmpty()) continue;
		if (const FAcMapMarkerRecord* Marker = MarkerStore.Find(Id); Marker && Marker->IsInDungeon())
		{
			continue; // a dungeon marker has no Dereth coordinates; the dungeon tab says what it is
		}
		if (const FAcMapMarkerRecord* Marker = MarkerStore.Find(Id))
		{
			// "Home - Your marker - 12.3N, 45.6E", its note (shortened) on the line under it.
			const FString Line = FormatMapPoiDetails(Marker->Name,
				NSLOCTEXT("MattekarMap", "YourMarker", "Your marker"), Marker->NorthSouth, Marker->EastWest,
				FString());
			const FString Note = ShortenMapMarkerNote(Marker->Note);
			return Note.IsEmpty() ? Line : Line + TEXT("\n") + Note;
		}
		EnsurePoiFeatures(PoiLevel);
		if (const FMattekarMapPoiFeature* Feature = PoiFeaturesByLevel[PoiLevel].FindByPredicate(
			[&Id](const FMattekarMapPoiFeature& Value) { return Value.Id == Id; }))
		{
			if (Feature->Count > 1)
			{
				// A group names what it holds and how to open it; no kind column, no centroid coordinates.
				return FString::Printf(TEXT("%s - %s"), *Feature->Name, *Feature->Description);
			}
			double EastWest = 0.0;
			double NorthSouth = 0.0;
			AcMapCoordinates::FromNormalized(Feature->Normalized, EastWest, NorthSouth);
			return FormatMapPoiDetails(Feature->Name, AcMapLabels::CategoryLabel(Feature->Category), NorthSouth,
				EastWest, Feature->Description);
		}
		// A pinned location this zoom level draws inside a group still reads by itself.
		if (const FAcMapPoiRecord* Record = PoiStore.GetEffectiveRecords().FindByPredicate(
			[&Id](const FAcMapPoiRecord& Value) { return Value.Id == Id; }))
		{
			return FormatMapPoiDetails(Record->Name, AcMapLabels::CategoryLabel(Record->Category),
				Record->NorthSouth, Record->EastWest, Record->Description);
		}
	}
	return FString();
}

void UMattekarMapSubsystem::SetMarkerPlayerMessage(const FString& Message, bool bWarning)
{
	MarkerPlayerMessage = Message;
	bMarkerPlayerMessageWarning = bWarning;
}

void UMattekarMapSubsystem::SetSessionInWorld(bool bValue)
{
	if (bSessionInWorld == bValue)
	{
		return;
	}
	bSessionInWorld = bValue;
	if (!bSessionInWorld)
	{
		CloseMap();
	}
}

bool UMattekarMapSubsystem::OpenMap()
{
	if (!bSessionInWorld || !bPresentationAllowed)
	{
		return false;
	}
	bOpenRequested = true;
	if (MapWindow == nullptr)
	{
		TSubclassOf<UAcMapWindow> WindowClass = UAcMapWindow::StaticClass();
		if (!MapWindowClass.IsNull())
		{
			if (UClass* Resolved = MapWindowClass.LoadSynchronous();
				Resolved != nullptr && Resolved->IsChildOf(UAcMapWindow::StaticClass()))
			{
				WindowClass = Resolved;
			}
		}
		MapWindow = CreateWidget<UAcMapWindow>(GetWorld(), WindowClass);
		if (MapWindow == nullptr)
		{
			bOpenRequested = false;
			return false;
		}
		MapWindow->InitializeMap(this);
		// ADR 0046 P2: the window manager hosts the window in the window band.
		UAcUiWindowManager* WindowManager = UAcUiWindowManager::Get(GetWorld());
		if (WindowManager == nullptr || !WindowManager->Present(MapWindow))
		{
			UE_LOG(LogAcUi, Error, TEXT("Map window could not be presented"));
			MapWindow = nullptr;
			bOpenRequested = false;
			return false;
		}
		if (!MapWindow->HasRequiredMapBindings() && WindowClass != UAcMapWindow::StaticClass())
		{
			UE_LOG(LogAcUi, Error,
				TEXT("Configured map window is missing required bindings; using native map window"));
			UAcMapWindow* RejectedWindow = MapWindow;
			MapWindow = nullptr;
			RejectedWindow->RemoveFromParent();
			RejectedWindow->ReleaseSlateResources(true);
			MapWindow = CreateWidget<UAcMapWindow>(GetWorld(), UAcMapWindow::StaticClass());
			if (MapWindow == nullptr)
			{
				bOpenRequested = false;
				return false;
			}
			MapWindow->InitializeMap(this);
			WindowManager->Present(MapWindow);
		}
		if (!MapWindow->HasRequiredMapBindings())
		{
			MapWindow->RemoveFromParent();
			MapWindow = nullptr;
			bOpenRequested = false;
			return false;
		}
	}
	MapWindow->SetMapPresentationVisible(bPresentationAllowed);
	if (bPresentationAllowed)
	{
		if (UMattekarCursorSubsystem* Cursor =
			GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->SetRoleLease(TEXT("map.window"), AC_CURSOR_ROLE_ARROW, 650);
			Cursor->SetVisibilityLease(TEXT("map.window"), true, 650);
		}
	}
	return true;
}

void UMattekarMapSubsystem::CloseMap()
{
	bOpenRequested = false;
	// The status line reports what was just done in the window: a reopened Map starts without it.
	SetMarkerPlayerMessage(TEXT(""), false);
	SetHoveredPoi(FString());
	if (Model != nullptr) Model->SetCursorCoordinates(false);
	if (MapWindow != nullptr)
	{
		UAcMapWindow* ClosingWindow = MapWindow;
		MapWindow = nullptr;
		// Hidden first, so the window leaves the window manager's stack (and so the Escape
		// order) now rather than when its Slate widget is released.
		ClosingWindow->SetMapPresentationVisible(false);
		// Hiding applies what was typed for the edited marker: its success line goes too, but a refused
		// write stays for the next open, so text that could not be stored is not lost silently.
		if (!IsMarkerPlayerMessageWarning())
		{
			SetMarkerPlayerMessage(TEXT(""), false);
		}
		ClosingWindow->RemoveFromParent();
		// The map window is recreated on the next open. Release its cached Slate
		// hierarchy now so a prompt application shutdown cannot destroy map-owned
		// widgets after FSlateApplication has already gone away.
		ClosingWindow->ReleaseSlateResources(true);
	}
	if (GetGameInstance() != nullptr)
	{
		if (UMattekarCursorSubsystem* Cursor =
			GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->ClearVisibilityLease(TEXT("map.window"));
			Cursor->ClearRoleLease(TEXT("map.window"));
		}
	}
}

void UMattekarMapSubsystem::ToggleMap()
{
	if (IsMapOpen()) CloseMap();
	else OpenMap();
}

bool UMattekarMapSubsystem::IsMapOpen() const
{
	return bOpenRequested && MapWindow != nullptr;
}

bool UMattekarMapSubsystem::IsMapPointerBlockingRegistered() const
{
	return MapWindow != nullptr && MapWindow->IsMapPointerBlockingRegistered();
}

#if WITH_EDITOR
bool UMattekarMapSubsystem::RunWindowAcceptanceProbes(FString& OutPointerResult,
	FString& OutAccessibilityResult)
{
	if (MapWindow == nullptr)
	{
		OutPointerResult = TEXT("not_ready: map window is unavailable");
		OutAccessibilityResult = TEXT("not_ready: map window is unavailable");
		return false;
	}
	const bool bPointerPassed = MapWindow->RunPointerAcceptanceProbe(OutPointerResult);
	const bool bAccessibilityPassed =
		MapWindow->RunAccessibilityAcceptanceProbe(OutAccessibilityResult);
	return bPointerPassed && bAccessibilityPassed;
}

bool UMattekarMapSubsystem::RunConfiguredWindowFallbackProbe(
	TSubclassOf<UAcMapWindow> IncompleteClass, FString& OutResult)
{
	if (IncompleteClass == nullptr || IncompleteClass == UAcMapWindow::StaticClass() ||
		!bSessionInWorld || !bPresentationAllowed)
	{
		OutResult = TEXT("not_ready: incomplete configured window probe is unavailable");
		return false;
	}
	const TSoftClassPtr<UAcMapWindow> PriorClass = MapWindowClass;
	const bool bWasOpen = IsMapOpen();
	CloseMap();
	MapWindowClass = TSoftClassPtr<UAcMapWindow>(IncompleteClass);
	const bool bOpened = OpenMap();
	const bool bFellBack = bOpened && MapWindow != nullptr &&
		MapWindow->GetClass() == UAcMapWindow::StaticClass() &&
		MapWindow->HasRequiredMapBindings() && IsMapPointerBlockingRegistered();
	CloseMap();
	MapWindowClass = PriorClass;
	const bool bRestored = !bWasOpen || OpenMap();
	OutResult = FString::Printf(TEXT("configured_incomplete=1 fallback=%d restored=%d"),
		bFellBack ? 1 : 0, bRestored ? 1 : 0);
	return bFellBack && bRestored;
}
#endif

bool UMattekarMapSubsystem::RunPackagedMarkerAcceptance(const FString& Phase,
	FString& OutResult)
{
	OutResult.Reset();
	if (Phase == TEXT("create"))
	{
		if (!MarkerStore.IsWritable() || !MarkerStore.GetRecords().IsEmpty())
		{
			OutResult = TEXT("create_requires_empty_writable_scope");
			return false;
		}
		FString Id;
		FString Diagnostic;
		const bool bCreated = MarkerStore.Create(17.25, -42.5,
			TEXT("P5 packaged restart marker"), TEXT("persist across packaged restart"),
			TEXT("waypoint"), TEXT("violet"), Id, Diagnostic);
		const bool bFiles = bCreated && FPaths::FileExists(MarkerStore.GetPath()) &&
			FPaths::FileExists(MarkerStore.GetPath() + TEXT(".lkg"));
		OutResult = FString::Printf(TEXT("created=%d files=%d id=%s diagnostic=\"%s\""),
			bCreated ? 1 : 0, bFiles ? 1 : 0, *Id, *Diagnostic);
		return bCreated && bFiles;
	}
	if (Phase != TEXT("verify"))
	{
		OutResult = TEXT("phase_must_be_create_or_verify");
		return false;
	}

	const FAcMapMarkerRecord* Persisted = MarkerStore.GetRecords().FindByPredicate(
		[](const FAcMapMarkerRecord& Record)
		{
			return Record.Name == TEXT("P5 packaged restart marker") &&
				FMath::IsNearlyEqual(Record.EastWest, 17.25) &&
				FMath::IsNearlyEqual(Record.NorthSouth, -42.5);
		});
	const FString Id = Persisted != nullptr ? Persisted->Id : FString();
	SetSessionInWorld(true);
	SetPresentationAllowed(true);
	const bool bOpened = OpenMap();
	const bool bUiComplete = bOpened && MapWindow != nullptr &&
		MapWindow->HasRequiredMapBindings() && IsMapPointerBlockingRegistered();
	FString Diagnostic;
	const bool bUpdated = Persisted != nullptr && UpdatePersonalMarker(Id,
		TEXT("P5 packaged restart marker verified"), TEXT("reloaded and updated"),
		TEXT("star"), TEXT("green"), Diagnostic);
	const bool bReloaded = bUpdated && MarkerStore.Load(Diagnostic);
	const FAcMapMarkerRecord* Reloaded = bReloaded ? MarkerStore.Find(Id) : nullptr;
	const bool bPersisted = Reloaded != nullptr &&
		Reloaded->Name == TEXT("P5 packaged restart marker verified") &&
		Reloaded->IconKey == TEXT("star") && Reloaded->ColorKey == TEXT("green");
	const bool bDeleted = bPersisted && DeletePersonalMarker(Id, Diagnostic);
	CloseMap();
	const FString Path = MarkerStore.GetPath();
	if (bDeleted)
	{
		IFileManager::Get().Delete(*Path, false, true, true);
		IFileManager::Get().Delete(*(Path + TEXT(".lkg")), false, true, true);
	}
	OutResult = FString::Printf(
		TEXT("restart=%d ui=%d update=%d reload=%d delete=%d diagnostic=\"%s\""),
		Persisted != nullptr ? 1 : 0, bUiComplete ? 1 : 0, bUpdated ? 1 : 0,
		bPersisted ? 1 : 0, bDeleted ? 1 : 0, *Diagnostic);
	return Persisted != nullptr && bUiComplete && bUpdated && bPersisted && bDeleted;
}

void UMattekarMapSubsystem::SetPresentationAllowed(bool bAllowed)
{
	if (bPresentationAllowed == bAllowed) return;
	bPresentationAllowed = bAllowed;
	if (!bPresentationAllowed && Model != nullptr) Model->SetCursorCoordinates(false);
	if (!bPresentationAllowed)
	{
		SetHoveredPoi(FString());
		if (MapWindow != nullptr) MapWindow->SetMapPresentationVisible(false);
		if (UMattekarCursorSubsystem* Cursor = GetGameInstance() != nullptr
			? GetGameInstance()->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
		{
			Cursor->ClearVisibilityLease(TEXT("map.window"));
			Cursor->ClearRoleLease(TEXT("map.window"));
		}
	}
	else if (bOpenRequested)
	{
		OpenMap();
	}
}

static FAcInstalledWorldMap ResolveInstalledWorldMap()
{
	const FString& Source = AcWorldSet::GetSourceIdentity();
	FAcInstalledWorldMap Selection;
	Selection.PoiSource.bUseRetailCatalog = AcWorldSet::IsRetailWorld();
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("MattekarMapPack="), Override) && !Override.IsEmpty())
	{
		Selection.PackPath = FPaths::ConvertRelativePathToFull(Override);
		return Selection;
	}
	Override = CVarMapPackPath.GetValueOnGameThread();
	if (!Override.IsEmpty())
	{
		Selection.PackPath = FPaths::ConvertRelativePathToFull(Override);
		return Selection;
	}
	const FString GameDirectory = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPlatformProcess::BaseDir(), TEXT(".."), TEXT(".."), TEXT("..")));
	Selection = AcFindInstalledWorldMap(GameDirectory, Source);
	if (!Selection.PackPath.IsEmpty())
	{
		return Selection;
	}
	return AcFindInstalledWorldMap(FPlatformProcess::BaseDir(), Source);
}

void UMattekarMapSubsystem::HandleWorldSourceChanged()
{
	Pack.Reset();
	TileCache.Reset();
	ActivePoiSource = FAcMapPoiSource{};
	ActivePoiSource.bUseRetailCatalog = AcWorldSet::IsRetailWorld();
	PoiStore.Load(PoiDiagnostic, ActivePoiSource);
	RebuildPoiFeatures();
	ReloadForWorld();
}

void UMattekarMapSubsystem::Reload()
{
	if (bShuttingDown || !Model || Model->GetAvailability() == EMattekarMapAvailability::Loading)
	{
		return;
	}
	ReloadForWorld();
}

void UMattekarMapSubsystem::ReloadForWorld()
{
	if (bShuttingDown || !Model)
	{
		return;
	}
	if (WorkCancellation) WorkCancellation->Store(true);
	WorkCancellation = MakeShared<TAtomic<bool>, ESPMode::ThreadSafe>(false);
	const uint64 Generation = ++LoadGeneration;
	const FAcInstalledWorldMap Selection = ResolveInstalledWorldMap();
	PendingPoiSource = Selection.PoiSource;
	ResolvedPackPath = Selection.PackPath;
	PendingTiles.Reset();
	LastTileDiagnostic.Reset();
	if (ResolvedPackPath.IsEmpty())
	{
		Model->SetAvailability(EMattekarMapAvailability::Unavailable,
			FText::FromString(TEXT("No world map is installed for this server.")));
		return;
	}
	const FString PackPath = ResolvedPackPath;
	const FString IdentityPath = FPaths::Combine(FPaths::GetPath(PackPath),
		TEXT("mattekar.identity.json"));
	UE_LOG(LogAcUi, Display, TEXT("AC_MAP_RUNTIME_LOAD pack=%s identity=%s"),
		*PackPath, *IdentityPath);
	Model->SetAvailability(EMattekarMapAvailability::Loading,
		FText::FromString(TEXT("Loading installed map...")));
	TWeakObjectPtr<UMattekarMapSubsystem> WeakThis(this);
	TSharedPtr<FMattekarMapAsyncState, ESPMode::ThreadSafe> State = AsyncState;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation = WorkCancellation;
	PruneMapCallbacks(State);
	WorkerTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
		[WeakThis, State, Cancellation, Generation, PackPath, IdentityPath, PackDigest = Selection.PackDigest]()
	{
		FString Error;
		bool bUnsupported = false;
		TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Loaded =
			FMattekarMapPack::Load(PackPath, IdentityPath, Error, bUnsupported,
				Cancellation.Get(), PackDigest);
		// A directory generation can switch between opening the pack and its sidecar.
		// Retry once so that race resolves to either complete generation, never a mixed pair.
		if (!Loaded && !bUnsupported &&
			(Error.Contains(TEXT("identity")) || Error.Contains(TEXT("unavailable"))))
		{
			Loaded = FMattekarMapPack::Load(PackPath, IdentityPath, Error, bUnsupported,
				Cancellation.Get(), PackDigest);
		}
		FGraphEventRef Callback = FFunctionGraphTask::CreateAndDispatchWhenReady(
			[WeakThis, Generation, Loaded = MoveTemp(Loaded), Error = MoveTemp(Error), bUnsupported]() mutable
		{
			if (WeakThis.IsValid())
			{
				WeakThis->FinishLoad(Generation, MoveTemp(Loaded), Error, bUnsupported);
			}
		}, TStatId(), nullptr, ENamedThreads::GameThread);
		FScopeLock Lock(&State->Mutex);
		State->Callbacks.Add(MoveTemp(Callback));
	}));
}

void UMattekarMapSubsystem::FinishLoad(uint64 Generation,
	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Loaded, const FString& Error,
	bool bUnsupported)
{
	if (bShuttingDown || Generation != LoadGeneration || Model == nullptr)
	{
		return;
	}
	if (!Loaded)
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_MAP_RUNTIME_FAILED pack=%s error=%s"),
			*ResolvedPackPath, *Error);
		if (Pack)
		{
			Model->SetAvailability(EMattekarMapAvailability::Ready,
				FText::FromString(FString::Printf(
					TEXT("Reload failed; retaining the validated map: %s"), *Error)),
				Pack->GetFormat(), Pack->GetLandblockCount());
			return;
		}
		Model->SetAvailability(bUnsupported ? EMattekarMapAvailability::Unsupported
			: (Error.Contains(TEXT("unavailable")) ? EMattekarMapAvailability::Unavailable
				: EMattekarMapAvailability::Invalid), FText::FromString(Error));
		return;
	}
	Pack = MoveTemp(Loaded);
	ActivePoiSource = MoveTemp(PendingPoiSource);
	PoiStore.Load(PoiDiagnostic, ActivePoiSource);
	RebuildPoiFeatures();
	TileCache.Reset();
	LastTileDiagnostic.Reset();
	Model->SetAvailability(EMattekarMapAvailability::Ready,
		FText::FromString(TEXT("Installed map is ready.")), Pack->GetFormat(),
		Pack->GetLandblockCount());
	UE_LOG(LogAcUi, Display, TEXT("AC_MAP_RUNTIME_READY pack=%s format=%u landblocks=%u"),
		*ResolvedPackPath, Pack->GetFormat(), Pack->GetLandblockCount());
	RequestTile({8, 0, 0});
}

UTexture2D* UMattekarMapSubsystem::FindTile(const FMattekarMapTileKey& Key)
{
	if (FMattekarMapCachedTile* Entry = TileCache.Find(Key))
	{
		Entry->LastUse = ++UseSerial;
		return Entry->Texture;
	}
	return nullptr;
}

void UMattekarMapSubsystem::RequestTile(const FMattekarMapTileKey& Key)
{
	if (bShuttingDown || !Pack || TileCache.Contains(Key) || PendingTiles.Contains(Key) ||
		ActiveTileTasks >= MaximumPendingTiles)
	{
		return;
	}
	const int32 Span = Key.Level >= 0 && Key.Level <= 8 ? 1 << Key.Level : 0;
	const int32 Count = Span > 0 ? 256 / Span : 0;
	if (Count == 0 || Key.X < 0 || Key.Y < 0 || Key.X >= Count || Key.Y >= Count)
	{
		return;
	}
	PendingTiles.Add(Key);
	++ActiveTileTasks;
	const uint64 Generation = LoadGeneration;
	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> CurrentPack = Pack;
	TWeakObjectPtr<UMattekarMapSubsystem> WeakThis(this);
	TSharedPtr<FMattekarMapAsyncState, ESPMode::ThreadSafe> State = AsyncState;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> Cancellation = WorkCancellation;
	PruneMapCallbacks(State);
	WorkerTasks.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	WorkerTasks.Add(Async(EAsyncExecution::ThreadPool,
		[WeakThis, State, Cancellation, Generation, CurrentPack, Key]()
	{
		TArray<FColor> Pixels;
		FString Error;
		// A failed render's pixels are discarded with its error (FinishTile); only a drawn tile is laid on the page.
		if (CurrentPack->RenderTile(Key, Pixels, Error, Cancellation.Get()))
		{
			AcMapAtlas::GradeTile(Pixels, Key.Level);
		}
		FGraphEventRef Callback = FFunctionGraphTask::CreateAndDispatchWhenReady(
			[WeakThis, Generation, Key, Pixels = MoveTemp(Pixels), Error = MoveTemp(Error)]() mutable
		{
			if (WeakThis.IsValid())
			{
				WeakThis->FinishTile(Generation, Key, MoveTemp(Pixels), Error);
			}
		}, TStatId(), nullptr, ENamedThreads::GameThread);
		FScopeLock Lock(&State->Mutex);
		State->Callbacks.Add(MoveTemp(Callback));
	}));
}

void UMattekarMapSubsystem::FinishTile(uint64 Generation, FMattekarMapTileKey Key,
	TArray<FColor> Pixels, const FString& Error)
{
	ActiveTileTasks = FMath::Max(0, ActiveTileTasks - 1);
	if (bShuttingDown || Generation != LoadGeneration)
	{
		return;
	}
	PendingTiles.Remove(Key);
	if (!Pack || !Error.IsEmpty() || Pixels.Num() != 128 * 128)
	{
		LastTileDiagnostic = Error.IsEmpty()
			? FString::Printf(TEXT("tile %d/%d/%d returned %d pixels"),
				Key.Level, Key.X, Key.Y, Pixels.Num())
			: Error.Left(512);
		return;
	}
	UTexture2D* Texture = UTexture2D::CreateTransient(128, 128, PF_B8G8R8A8,
		*FString::Printf(TEXT("MattekarMap_%d_%d_%d"), Key.Level, Key.X, Key.Y));
	if (Texture == nullptr || Texture->GetPlatformData() == nullptr ||
		Texture->GetPlatformData()->Mips.Num() == 0)
	{
		LastTileDiagnostic = FString::Printf(TEXT("tile %d/%d/%d texture allocation failed"),
			Key.Level, Key.X, Key.Y);
		return;
	}
	Texture->SRGB = true;
	Texture->Filter = TF_Bilinear;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
	void* Destination = Mip.BulkData.Lock(LOCK_READ_WRITE);
	FMemory::Memcpy(Destination, Pixels.GetData(), Pixels.Num() * sizeof(FColor));
	Mip.BulkData.Unlock();
	FAcRuntimeTexture::FreeMipsOnUpload(*Texture->GetPlatformData());
	Texture->UpdateResource();
	FMattekarMapCachedTile& Entry = TileCache.Add(Key);
	Entry.Texture = Texture;
	Entry.LastUse = ++UseSerial;
	TrimCache();
}

void UMattekarMapSubsystem::TrimCache()
{
	while (TileCache.Num() > CacheTargetTiles)
	{
		const FMattekarMapTileKey Root{8, 0, 0};
		const FMattekarMapTileKey* OldestKey = nullptr;
		uint64 OldestUse = MAX_uint64;
		for (const TPair<FMattekarMapTileKey, FMattekarMapCachedTile>& Pair : TileCache)
		{
			if (!(Pair.Key == Root) && Pair.Value.LastUse < OldestUse)
			{
				OldestUse = Pair.Value.LastUse;
				OldestKey = &Pair.Key;
			}
		}
		if (OldestKey == nullptr)
		{
			break;
		}
		const FMattekarMapTileKey RemoveKey = *OldestKey;
		TileCache.Remove(RemoveKey);
	}
}

FString UMattekarMapSubsystem::DescribeState() const
{
	const TCHAR* Availability = TEXT("uninitialized");
	if (Model != nullptr)
	{
		switch (Model->GetAvailability())
		{
		case EMattekarMapAvailability::Unavailable: Availability = TEXT("unavailable"); break;
		case EMattekarMapAvailability::Loading: Availability = TEXT("loading"); break;
		case EMattekarMapAvailability::Ready: Availability = TEXT("ready"); break;
		case EMattekarMapAvailability::Invalid: Availability = TEXT("invalid"); break;
		case EMattekarMapAvailability::Unsupported: Availability = TEXT("unsupported"); break;
		}
	}
	return FString::Printf(TEXT("availability=%s session=%d open=%d presentation=%d marker=%d "
		"coordinates=%d pack=%s cache=%d pending=%d active_tasks=%d pois=%d personal_markers=%d "
		"%s diagnostic=%s poi_diagnostic=%s marker_diagnostic=%s tile_error=%s"),
		Availability, bSessionInWorld ? 1 : 0, IsMapOpen() ? 1 : 0,
		bPresentationAllowed ? 1 : 0,
		Model != nullptr && Model->HasPlayerPosition() ? 1 : 0,
		Model != nullptr && Model->IsPlayerCoordinateQueryValid() ? 1 : 0,
		*ResolvedPackPath, TileCache.Num(), PendingTiles.Num(), ActiveTileTasks,
		Model != nullptr ? GetPoiFeatureCount(Model->GetZoomLevel()) : 0,
		MarkerStore.GetRecords().Num(),
		Pack ? *Pack->Describe() : TEXT(""), Model ? *Model->GetDiagnostic().ToString() : TEXT(""),
		*PoiDiagnostic, *MarkerDiagnostic, *LastTileDiagnostic);
}
