#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "UObject/SoftObjectPtr.h"
#include "AcMapDerethTime.h"
#include "AcMapPoi.h"
#include "AcMapMarker.h"
#include "AcMapRecall.h"
#include "AcMapSeenPlaces.h"

#include "MattekarMapSubsystem.generated.h"

class FConfigFile;
class FOutputDevice;
class UAcDungeonMapService;
class FMattekarMapPack;
struct FMattekarMapAsyncState;
class UAcMapModel;
class UAcMapWindow;
class UTexture2D;

USTRUCT(BlueprintType)
struct FMattekarMapTileKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map")
	int32 Level = 8;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map")
	int32 X = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Map")
	int32 Y = 0;
	/** Browned like an old chart (AcMapAtlas::GradeParchment), for the creator's town map. */
	bool bParchment = false;

	bool operator==(const FMattekarMapTileKey& Other) const
	{
		return Level == Other.Level && X == Other.X && Y == Other.Y && bParchment == Other.bParchment;
	}
};

FORCEINLINE uint32 GetTypeHash(const FMattekarMapTileKey& Key)
{
	return HashCombine(HashCombine(HashCombine(GetTypeHash(Key.Level), GetTypeHash(Key.X)), GetTypeHash(Key.Y)),
		GetTypeHash(Key.bParchment));
}

USTRUCT()
struct FMattekarMapCachedTile
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Texture;
	uint64 LastUse = 0;
};

struct FMattekarMapPoiFeature
{
	FString Id;
	FString Category;
	FString Name;
	FString Description;
	FString IconKey;
	FString ColorKey;
	FVector2D Normalized = FVector2D::ZeroVector;
	int32 Count = 0;
	EAcMapPoiOrigin Origin = EAcMapPoiOrigin::Canonical;
	/** Where the symbol grid moves the symbol at full strength, normalized (AcMapSymbolGrid); Normalized stays true. */
	FVector2D GridOffset = FVector2D::ZeroVector;
};

/** A place the Map was asked to show (coordinates clicked in chat, #10473), marked until the player lets go of it. */
struct FMattekarMapPlaceMark
{
	FVector2D Normalized = FVector2D::ZeroVector;
	/** Signed map coordinates: east and north positive. */
	double EastWest = 0.0;
	double NorthSouth = 0.0;
};

/** Owns ACMP loading, compatibility state, and the bounded asynchronous map tile cache. */
UCLASS(Config = Game, DefaultConfig)
class ACBRIDGE_API UMattekarMapSubsystem final : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	UFUNCTION(BlueprintPure, Category = "Mattekar|Map")
	UAcMapModel* GetMapModel() const { return Model; }
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Map")
	void Reload();
	/** Recheck the map when the accepted DAT slot changes, even if the iterations match. */
	void RefreshWorldSource();
	/** ADR 0058: the dungeon map model the radar draws from. */
	UAcDungeonMapService* GetDungeonMaps() const { return DungeonMaps; }

	UTexture2D* FindTile(const FMattekarMapTileKey& Key);
	void RequestTile(const FMattekarMapTileKey& Key);
	FString DescribeState() const;
	FString GetResolvedPackPath() const { return ResolvedPackPath; }
	void SetSessionInWorld(bool bValue);
	bool IsSessionInWorld() const { return bSessionInWorld; }
	bool OpenMap();
	void CloseMap();
	/**
	 * #10473: open the Map (or bring it forward) on Dereth at these signed map coordinates, with a mark there that
	 * lasts until a click on empty map or the Map's close. False off the map, or where the Map cannot open.
	 */
	bool ShowPlace(double EastWest, double NorthSouth);
	/** The place marked now (ShowPlace); unset with none. */
	const TOptional<FMattekarMapPlaceMark>& GetPlaceMark() const { return PlaceMark; }
	void ToggleMap();
	bool IsMapOpen() const;
	bool IsPresentationAllowed() const { return bPresentationAllowed; }
	void SetPresentationAllowed(bool bAllowed);
	void SetMapPointerGestureActive(bool bActive) { bMapPointerGestureActive = bActive; }
	bool IsMapPointerGestureActive() const { return bMapPointerGestureActive; }
	bool IsMapPointerBlockingRegistered() const;
#if WITH_EDITOR
	bool RunWindowAcceptanceProbes(FString& OutPointerResult,
		FString& OutAccessibilityResult);
	bool RunConfiguredWindowFallbackProbe(TSubclassOf<UAcMapWindow> IncompleteClass,
		FString& OutResult);
#endif
	void QueryPoiFeatures(int32 Level, const FBox2D& Bounds,
		TArray<FMattekarMapPoiFeature>& OutFeatures) const;
	/**
	 * The nearest pin or group within the radius of where its symbol is drawn: its GridOffset at GridStrength
	 * (AcMapSymbolGrid::Strength), and a pin's head above the spot its tip marks (AcMapAtlas::SymbolLift; PixelNormalized
	 * is one screen pixel in normalized units, 0 to ignore the lift). Region labels are never returned (the surface hits
	 * their text).
	 */
	bool FindPoiFeatureAt(int32 Level, FVector2D Normalized, double RadiusNormalized, double GridStrength,
		double PixelNormalized, FMattekarMapPoiFeature& OutFeature) const;
	void SetHoveredPoi(const FString& Id);
	/**
	 * A click on a location or marker: with "Zoom in when I click a location" on (the default) the Map
	 * flies to it and zooms in 3 levels; off, it is pinned for its details and the view stays (following
	 * too). A group always zooms in, its only action. A region's name flies to the region and zooms in
	 * to level 4 (one level in when already that close) and is never focused or pinned.
	 */
	void ActivatePoiFeature(const FMattekarMapPoiFeature& Feature);
	/** Let go of the pinned and focused location or marker and the place mark (a click on empty map); the hover stays. */
	void ClearPoiSelection();
	// True once (then cleared) after a cluster/POI activation, so the map surface animates
	// the pan to the target ("fly to") instead of snapping the center. IsMapFlyToPending
	// peeks without clearing, so the surface can defer the request when it cannot honor it
	// this frame (e.g. a gesture owns the surface).
	bool ConsumeMapFlyTo();
	bool IsMapFlyToPending() const { return bFlyToRequested; }
	void SetPoiSearchText(const FString& Search);
	FString GetPoiSearchText() const { return PoiSearchText; }
	void SetPoiCategoryVisible(const FString& Category, bool bVisible);
	void SetCanonicalPoisVisible(bool bVisible);
	void SetUserPoisVisible(bool bVisible);
	void ReloadPois();
	bool ImportPois(const FString& SourcePath, bool bReplace, bool bConfirmed,
		FString& OutDiagnostic);
	FString GetPoiDiagnostic() const { return PoiDiagnostic; }
	FString GetPoiDetails() const;
	int32 GetPoiFeatureCount(int32 Level) const;
	/** The town or outpost at these map coordinates, by the game's own locations (not the player's); empty in the wild. */
	FString FindTownName(double EastWest, double NorthSouth) const;
	/** Where the town or outpost of this name stands (normalized, north up), by the same locations. */
	bool FindTownPlace(const FString& Name, FVector2D& OutNormalized) const;
	bool IsPoiHovered(const FString& Id) const { return HoveredPoiId == Id; }
	const FString& GetHoveredPoi() const { return HoveredPoiId; }
	/** The hovered location's, marker's or group's; empty with none. */
	FString GetHoveredPoiName() const;
	bool HasPinnedPoi() const { return !PinnedPoiId.IsEmpty(); }
	/** Where Feature's symbol is drawn, normalized: on the grid by GridStrength, and a pin's head above its spot. */
	static FVector2D FindPoiSymbol(const FMattekarMapPoiFeature& Feature, int32 Level, double GridStrength, double PixelNormalized);
	bool IsPoiFocused(const FString& Id) const { return FocusedPoiId == Id; }
	bool IsPoiPinned(const FString& Id) const { return PinnedPoiId == Id; }
	bool IsPoiCategoryVisible(const FString& Category) const;
	bool AreCanonicalPoisVisible() const { return bCanonicalPoisVisible; }
	bool AreUserPoisVisible() const { return bUserPoisVisible; }
	void SetPersonalMarkersVisible(bool bVisible);
	bool ArePersonalMarkersVisible() const { return bPersonalMarkersVisible; }
	bool CreatePersonalMarkerAtPreferredPosition(const FString& Name, const FString& Note,
		const FString& IconKey, const FString& ColorKey, FString& OutDiagnostic);
	bool CreatePersonalMarkerAtCoordinates(double EastWest, double NorthSouth,
		const FString& Name, const FString& Note, const FString& IconKey,
		const FString& ColorKey, FString& OutId, FString& OutDiagnostic);
	bool UpdateSelectedPersonalMarker(const FString& Name, const FString& Note,
		const FString& IconKey, const FString& ColorKey, FString& OutDiagnostic);
	bool UpdatePersonalMarker(const FString& Id, const FString& Name, const FString& Note,
		const FString& IconKey, const FString& ColorKey, FString& OutDiagnostic);
	bool DeletePersonalMarker(const FString& Id, FString& OutDiagnostic);
	/** The pinned, focused or hovered marker. */
	bool GetSelectedPersonalMarker(FAcMapMarkerRecord& OutRecord) const;
	/** The marker the Map's editor shows: the pinned or focused one, never one only hovered. */
	bool GetEditedPersonalMarker(FAcMapMarkerRecord& OutRecord) const;
	bool GetPersonalMarker(const FString& Id, FAcMapMarkerRecord& OutRecord) const;
	/** Every personal marker, Dereth's and the dungeons' (a copy). */
	void GetPersonalMarkers(TArray<FAcMapMarkerRecord>& OutRecords) const;
	/** Starts dragging a marker grabbed at GrabbedAt (the pointer, normalized), which stays under the pointer. */
	bool BeginPersonalMarkerDrag(const FMattekarMapPoiFeature& Feature, const FVector2D& GrabbedAt);
	/** The pointer's place in the drag (normalized): the marker moves with it, keeping its grab offset. */
	void PreviewPersonalMarkerDrag(FVector2D Normalized);
	bool FinishPersonalMarkerDrag(bool bCommit, FString& OutDiagnostic);
	/**
	 * ADR 0058: a personal marker inside a dungeon, standing in Cell of Landblock at Position (landblock-local metres).
	 * Created, it is the selected (pinned) marker, as a Dereth one is.
	 */
	bool CreateDungeonMarker(uint32 Landblock, uint16 Cell, const FVector& Position, const FString& Name,
		const FString& Note, const FString& IconKey, const FString& ColorKey, FString& OutId, FString& OutDiagnostic);
	bool MoveDungeonMarker(const FString& Id, uint16 Cell, const FVector& Position, FString& OutDiagnostic);
	/** The personal markers inside a dungeon landblock. */
	void GetDungeonMarkers(uint32 Landblock, TArray<FAcMapMarkerRecord>& OutRecords) const;
	/** Pins a personal marker (the editor shows it), as a click on it does; an empty id lets go of the selection. */
	void SelectPersonalMarker(const FString& Id);
	FString GetMarkerDiagnostic() const { return MarkerDiagnostic; }
	/** The Map's status line: the last marker or "Reload locations" result, in the player's words. */
	FString GetMarkerPlayerMessage() const { return MarkerPlayerMessage; }
	/** The message is a refusal or a failure (the Map shows it in its warning tone). */
	bool IsMarkerPlayerMessageWarning() const { return bMarkerPlayerMessageWarning; }
	/** Say a result on the Map's status line (the Map's own: a copy from its menu, a marker's result). */
	void SetMarkerPlayerMessage(const FString& Message, bool bWarning);
	/** The Map's window while one is made (open or hidden), else null. */
	UAcMapWindow* GetMapWindow() const { return MapWindow; }
	int32 GetPersonalMarkerCount() const { return MarkerStore.GetRecords().Num(); }
	/** "Zoom in when I click a location" (MattekarUser.ini [Mattekar.Map] ClickZoomsIn, machine-wide; on by default). */
	bool IsClickZoomEnabled() const { return bClickZoomsIn; }
	/** Set the option and save it, except while tooling acts or the layout session is read-only. */
	void SetClickZoomEnabled(bool bEnabled);
	/**
	 * Settings > Interface > Reveal Whole Dungeon Maps (ADR 0058 section 4), flipped from the Map's settings menu for a
	 * player who just wants to see where they are going. Saved as Settings saves it, under SetClickZoomEnabled's rule.
	 */
	bool IsDungeonRevealAll() const;
	void SetDungeonRevealAll(bool bReveal);
	/**
	 * ADR 0026: the portals, lifestones and vendors the client shows the character this frame (Seconds, the client's
	 * clock). Each is remembered for that character and drawn with the Map's locations; a change saves within
	 * SeenPlacesSaveSeconds. A new PlayerIid saves the last character's places and loads its own.
	 */
	void ObserveSeenPlaces(uint32 PlayerIid, TConstArrayView<FAcSeenPlace> Sightings, double Seconds);
	/** Forgets the current character's seen places (ac.Map.SeenPlaces forget); how many it forgot. */
	int32 ForgetSeenPlaces();
	/** Lists the current character's seen places (ac.Map.SeenPlaces). */
	void DescribeSeenPlaces(FOutputDevice& Output) const;
	int32 GetSeenPlaceCount() const { return SeenPlaces.GetPlaces().Num(); }
	/**
	 * Writes the seen places now if they changed (the character left the world, or the game ends), and tries again any
	 * other character's whose save failed.
	 */
	void FlushSeenPlaces();
	/**
	 * Dev helper (#4917): an admin character (the server names one "+Name") may Ctrl+click the Map to teleport there.
	 * The map's bridge domain says whether the character may, each frame, and sends what is asked.
	 */
	/** Whether the character may teleport now; a teleport asked for and not yet sent is dropped when it may not. */
	void SetTeleportAllowed(bool bAllowed);
	bool IsTeleportAllowed() const { return bTeleportAllowed; }
	/** Asks to teleport the character to Normalized and says so on the status line; false when it may not. */
	bool RequestTeleport(FVector2D Normalized);
	/** The teleport asked for, once: its map coordinates (signed, east and north positive). */
	bool ConsumeTeleportRequest(double& OutEastWest, double& OutNorthSouth);
	/** The teleport taken could not be sent to the client: the status line says so, so the player clicks again. */
	void ReportTeleportNotSent();
	/** The server command that teleports to those coordinates ("@tele 42.13N 33.61E"). */
	static FString MakeTeleportCommand(double EastWest, double NorthSouth);
	/** The recalls the character can be offered now; one asked for and not yet sent is dropped when it no longer is. */
	void SetRecalls(TArray<EAcMapRecall> InRecalls);
	const TArray<EAcMapRecall>& GetRecalls() const { return Recalls; }
	/** Dereth's date and hour now by the server's clock; the map's bridge domain feeds it while the Map is open (#10340). */
	void SetDerethTime(FAcMapDerethTime Time) { DerethTime = MoveTemp(Time); }
	const FAcMapDerethTime& GetDerethTime() const { return DerethTime; }
	/** Asks for one of them; false when it is not offered. */
	bool RequestRecall(EAcMapRecall Recall);
	/** The recall asked for, once. */
	TOptional<EAcMapRecall> ConsumeRecallRequest();
	/** Sent, the Map closes, so the player sees the character recall; else the status line says it was not. */
	void FinishRecall(bool bSent);
	/**
	 * Read and save the Map's options in File (a test's own), never the player's MattekarUser.ini; loads it now. The
	 * options are the click zoom and the location filters ([Mattekar.Map] Filter.<key>, one per filter; a filter with no
	 * saved value takes its default: Settlements off, every other on).
	 */
	void SetOptionsConfigForTesting(FConfigFile* File);

private:
	friend struct FAcUiModelTestAccess;

	void FinishLoad(uint64 Generation, TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Loaded,
		TArray<FAcMapPoiRecord> Towns,
		const FString& Error, bool bUnsupported);
	void FinishTile(uint64 Generation, FMattekarMapTileKey Key, TArray<FColor> Pixels,
		const FString& Error);
	void TrimCache();
	void ReloadForWorld();
	void RebuildPoiFeatures(bool bClearSelection = true);
	void EnsurePoiFeatures(int32 Level) const;
	bool ResolvePreferredMarkerPosition(FVector2D& OutNormalized) const;
	FString SelectedPersonalMarkerId() const;
	void SetMarkerEditPlayerMessage(bool bSucceeded, const TCHAR* SucceededText, const TCHAR* FailedText);
	/** The file the Map's options live in: the test's, else MattekarUser.ini once Initialized, else none. */
	FConfigFile* GetOptionsConfig() const;
	void LoadOptions();
	/** Writes the options (the click zoom and every location filter, each on or off), unless tooling blocks it. */
	void SaveOptions();
	/** A location filter (a category, or canonical, user or personal) on or off; true when that changed it. */
	bool ApplyLocationFilter(const FString& Key, bool bVisible);
	bool IsLocationFilterOn(const FString& Key) const;
	bool IsOptionsWriteBlocked() const;
	/** ADR 0054: the lobby's login changed the account scope; the user locations and markers are that account's. */
	void HandleAccountScopeChanged();
	/** Each seen place the Map draws as a location, with the most zoomed-out level that shows it. */
	void ForEachSeenPlaceRecord(TFunctionRef<void(const FMattekarMapPoiFeature&, int32)> Visit) const;
	/**
	 * Writes the seen places if they changed; Seconds is when (the client's clock). In play that is on a worker
	 * (bInBackground); else the file is written when this returns.
	 */
	void SaveSeenPlaces(double Seconds, bool bInBackground = false);
	/** Saves the current character's places and lets them go; what does not save is kept in UnsavedSeenPlaces. */
	void SetAsideSeenPlaces(double Seconds);
	FDelegateHandle AccountScopeChangedHandle;
	FDelegateHandle WorldSourceChangedHandle;

	UPROPERTY(Transient)
	TObjectPtr<UAcMapModel> Model;
	UPROPERTY(Transient)
	TObjectPtr<UAcDungeonMapService> DungeonMaps = nullptr;
	UPROPERTY(Transient)
	TMap<FMattekarMapTileKey, FMattekarMapCachedTile> TileCache;
	TSet<FMattekarMapTileKey> PendingTiles;
	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Pack;
	TSharedPtr<FMattekarMapAsyncState, ESPMode::ThreadSafe> AsyncState;
	TSharedPtr<TAtomic<bool>, ESPMode::ThreadSafe> WorkCancellation;
	TArray<TFuture<void>> WorkerTasks;
	FString ResolvedPackPath;
	FString LastTileDiagnostic;
	FAcMapPoiStore PoiStore;
	FAcMapPoiSource ActivePoiSource;
	FAcMapPoiSource PendingPoiSource;
	FAcMapMarkerStore MarkerStore;
	FAcSeenPlaceStore SeenPlaces;
	/** A character's places whose save failed when it was set aside (a character or account switch), by iid. */
	TMap<uint32, FAcSeenPlaceStore> UnsavedSeenPlaces;
	double LastSeenPlacesSaveSeconds = 0.0;
	/** A test's directory for the seen places files, in place of the account's. */
	FString SeenPlacesDirectoryForTesting;
	static constexpr double SeenPlacesSaveSeconds = 5.0;
	mutable TArray<FMattekarMapPoiFeature> PoiFeaturesByLevel[9];
	mutable TMap<int32, TArray<int32>> PoiFeatureBucketsByLevel[9];
	mutable bool bPoiFeaturesBuilt[9]{};
	/** The largest GridOffset at each level, so a hit test reaches a symbol the grid moved under the pointer. */
	mutable double LargestGridOffsetByLevel[9]{};
	FString PoiSearchText;
	FString PoiDiagnostic;
	FString MarkerDiagnostic;
	FString MarkerPlayerMessage;
	FString HoveredPoiId;
	FString FocusedPoiId;
	FString PinnedPoiId;
	FString DraggedMarkerId;
	bool bMarkerPlayerMessageWarning = false;
	bool bMarkerReadOnlyNoticeShown = false;
	bool bPoiReadOnlyNoticeShown = false;
	bool bFlyToRequested = false;
	TOptional<FMattekarMapPlaceMark> PlaceMark;
	FVector2D DraggedMarkerPreview = FVector2D::ZeroVector;
	/** Whether the drag has taken a pointer place yet: until then a finish moves nothing. */
	bool bDraggedMarkerPreviewed = false;
	/** The dragged marker's spot less the point the pointer grabbed (a pin is grabbed by its head, above its spot). */
	FVector2D DraggedMarkerGrabOffset = FVector2D::ZeroVector;
	TSet<FString> VisiblePoiCategories;
	uint64 LoadGeneration = 0;
	uint64 UseSerial = 0;
	int32 ActiveTileTasks = 0;
	bool bShuttingDown = false;
	bool bSessionInWorld = false;
	bool bPresentationAllowed = true;
	bool bOpenRequested = false;
	bool bMapPointerGestureActive = false;
	bool bCanonicalPoisVisible = true;
	bool bUserPoisVisible = true;
	bool bPersonalMarkersVisible = true;
	bool bClickZoomsIn = true;
	bool bTeleportAllowed = false;
	bool bTeleportPending = false;
	double TeleportEastWest = 0.0;
	double TeleportNorthSouth = 0.0;
	TArray<EAcMapRecall> Recalls;
	FAcMapDerethTime DerethTime;
	TOptional<EAcMapRecall> PendingRecall;
	/** Initialize bound the options to MattekarUser.ini (a test's subsystem never is). */
	bool bUserOptionsBound = false;
	bool bUseTestOptionsConfig = false;
	FConfigFile* TestOptionsConfig = nullptr;

	UPROPERTY(EditAnywhere, Config, Category = "Mattekar|Map")
	TSoftClassPtr<UAcMapWindow> MapWindowClass;
	UPROPERTY(Transient)
	TObjectPtr<UAcMapWindow> MapWindow;
};
