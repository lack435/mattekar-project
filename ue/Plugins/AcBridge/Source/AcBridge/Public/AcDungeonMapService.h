#pragma once

#include "AcDungeonExplorationStore.h"
#include "AcDungeonRevealFade.h"
#include "Async/Future.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

#include "AcDungeonMapService.generated.h"

struct FAcDungeonMapArea;
struct FAcEnvCell;

/** A door the client published this frame (ADR 0058 section 6): its full cell id and frame, landblock metres. */
struct FAcDungeonDoorSighting
{
	uint32 CellId = 0;
	FVector Position{FVector::ZeroVector};
	FQuat Rotation{FQuat::Identity};
};

/** A portal, lifestone or switch the client published this frame (ADR 0058 section 6): its full cell id and origin. */
struct FAcDungeonLandmarkSighting
{
	EAcDungeonLandmarkKind Kind = EAcDungeonLandmarkKind::Portal;
	uint32 CellId = 0;
	FVector Position{FVector::ZeroVector};
	/** Its name (the radar's, else the world tooltip's), and a portal's destination once examined; empty when unknown. */
	FString Name;
	FString Destination;
};

/** What the map domain saw of the player this frame (ADR 0058 section 3). */
struct FAcDungeonMapObservation
{
	/** In an EnvCell known not to be SeenOutside, from a coherent world context. */
	bool bInEnclosedCell = false;
	/** The player character (its exploration is saved under its iid). */
	uint32 PlayerIid = 0;
	uint32 Landblock = 0;
	uint16 Cell = 0;
	/** The player object's landblock-local position, AC metres (x east, y north, z up). */
	FVector Position{FVector::ZeroVector};
	/** The radar's compass heading (clockwise from north), when the client published one this frame. */
	bool bHeadingValid = false;
	float HeadingDegrees = 0.0f;
	/** The doors the client published this frame, any cell (the service keeps those in the player's area). */
	TArray<FAcDungeonDoorSighting> Doors;
	/** The portals, lifestones and switches the client published this frame, any cell (kept as the doors are). */
	TArray<FAcDungeonLandmarkSighting> Landmarks;
	/**
	 * Doors and Landmarks hold every one the client knows this frame (its object list was not cut short), so one
	 * remembered beside the player but not among them may be gone.
	 */
	bool bSightingsComplete = false;
	/** When this was observed, in seconds (a clock that only moves forward). */
	double Seconds = 0.0;
};

/**
 * One entry of the dungeon name table: a name for a landblock's cells First..Last, or, when Cells is not empty, for the
 * enclosed area holding any of those cells (a dungeon sharing its landblock with others).
 */
struct FAcDungeonName
{
	uint16 First = 0x0100;
	uint16 Last = 0xFFFD;
	TArray<uint16> Cells;
	FString Name;
};

/** What the radar and the Map's dungeon view draw: the player's area and where the player stands in it. */
struct FAcDungeonMapView
{
	TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe> Area;
	FVector Position{FVector::ZeroVector};
	/** The cells the character stood in, and the ones a doorway beyond them. Valid until the next Observe. */
	const TSet<uint16>* Visited = nullptr;
	const TSet<uint16>* Glimpsed = nullptr;
	/** The doors the character has seen in the area's landblock. Valid until the next Observe. */
	const TArray<FAcDungeonDoor>* Doors = nullptr;
	/** The portals, lifestones and switches the character has seen there. Valid until the next Observe. */
	const TArray<FAcDungeonLandmark>* Landmarks = nullptr;
	/**
	 * When each cell of the area's landblock was visited or glimpsed this session (the reveal fade's), and the count of
	 * reveals so far, every landblock's (it only grows). Valid until the next Observe.
	 */
	const TMap<uint16, FAcDungeonReveal>* Reveals = nullptr;
	uint64 RevealCount = 0;
	/** Settings > Interface > Reveal Whole Dungeon Maps: draw every cell. */
	bool bRevealAll = false;
	bool bHeadingValid = false;
	float HeadingDegrees = 0.0f;
	/** The level the player stands on (an index into the area's LevelHeights, from the top). */
	int32 PlayerLevel = 0;
};

/**
 * ADR 0058's dungeon map model, owned by the map subsystem. The map domain reports the player's
 * cell each frame; the first time an enclosed area is needed it hands over a snapshot of the
 * landblock's cells and the area's map is built on a worker. Built areas are kept for the session
 * (a few, most recent first) and shared read-only with the radar.
 */
UCLASS(Transient)
class ACBRIDGE_API UAcDungeonMapService final : public UObject
{
	GENERATED_BODY()

public:
	void Observe(const FAcDungeonMapObservation& Observation);
	/** The native room geometry source changed. Keep exploration and rebuild the area on observation. */
	void SetGeometryRevision(uint64 Revision);

	/**
	 * The cell whose area must be built next, once; the caller answers with Build or BuildFailed. One
	 * build runs at a time: while it does, the player's latest cell waits, and is built after only if
	 * the running build's area does not hold it.
	 */
	bool TakeBuildRequest(uint32& OutLandblock, uint16& OutCell);
	void DeferBuild() { bRequestTaken = false; }
	void Build(uint32 Landblock, uint16 StartCell, TArray<TPair<uint32, FAcEnvCell>>&& Cells);
	void BuildFailed(uint32 Landblock, uint16 StartCell);

	/** ADR 0054: the lobby changed the account scope; exploration reloads for the next player seen. */
	void HandleAccountScopeChanged();
	/** Forget the player's position (bridge loss, logout). Built areas stay cached. */
	void ClearPosition();
	/** A frame the map domain could not observe (an incoherent world, a preview): every wait to forget starts over. */
	void InterruptSightings();
	/**
	 * ac.DungeonMap forget: the player starts the dungeon they stand in (bEverywhere: every dungeon) unexplored again, its
	 * doors and landmarks forgotten, and the file written at once. The cell they stand in is visited again on the next
	 * frame. Returns how many visited cells were forgotten; INDEX_NONE outside a dungeon, in a preview, or before the
	 * player's exploration has loaded.
	 */
	int32 ForgetExploration(bool bEverywhere);
	/** Wait for builds in flight and drop everything (subsystem shutdown). */
	void Shutdown();

	bool GetView(FAcDungeonMapView& OutView) const;
	/** Where the player stands in the area shown: false outside a built area, and in a preview (its pose is no one's). */
	bool GetPlayerPlace(uint32& OutLandblock, uint16& OutCell, FVector& OutPosition) const;

	/**
	 * ADR 0058 section 5: the curated name table (Resources/Map/dungeon_names_v1.json), loaded once when the
	 * subsystem starts. FindDungeonName returns the first entry whose cells AreaCells (the player's enclosed area)
	 * holds, else the narrowest entry whose range holds the cell, or an empty string.
	 */
	void LoadNames();
	FString FindDungeonName(uint32 Landblock, uint16 Cell, const TSet<uint16>* AreaCells = nullptr) const;
	/** Parses a name table; false (and OutError) when the document breaks the schema. */
	static bool ParseNames(const FString& Json, TMultiMap<uint32, FAcDungeonName>& OutNames, FString& OutError);
	FString Describe() const;

	/**
	 * The Map's dungeon view zoom step last used in an area this session (INDEX_NONE: none yet). The Map window is made
	 * anew each time it opens, so the view's zoom is kept here: reopened in the same dungeon, it keeps the player's. An
	 * area is its landblock and lowest cell, so two dungeons sharing a landblock keep their own.
	 */
	int32 FindViewZoom(const FAcDungeonMapArea& Area) const;
	void RememberViewZoom(const FAcDungeonMapArea& Area, int32 ZoomStep);
	/**
	 * The reveals the Map's dungeon page has shown on a level of an area (ADR 0058 section 6's reveal fade), kept here for
	 * the same reason and by the same key: a page showing that level again fades in everything revealed since in one
	 * animation.
	 */
	uint64 GetMapRevealsShown(const FAcDungeonMapArea& Area, int32 Level) const;
	void SetMapRevealsShown(const FAcDungeonMapArea& Area, int32 Level, uint64 Count);
	/** An area's key: its landblock and lowest cell (two dungeons sharing a landblock each have their own). */
	static uint64 GetAreaKey(const FAcDungeonMapArea& Area);

	/**
	 * The UI gallery's pose (ac.DungeonMap Preview): the player stands in this cell, whatever the world says,
	 * until ClearPreview. The area builds from the player's DATs as a visit's would; a preview records no
	 * exploration and shows the whole area. The heading turns the Map's player marker; the radar turns its compass,
	 * contacts and dungeon underlay together by the radar's own heading.
	 */
	void SetPreview(uint32 Landblock, uint16 Cell, const FVector& Position, float HeadingDegrees);
	void ClearPreview();
	bool IsPreviewing() const { return bPreviewing; }

private:
	friend struct FAcDungeonMapServiceTestAccess;
	using FAreaPtr = TSharedPtr<const FAcDungeonMapArea, ESPMode::ThreadSafe>;

	void ObserveArea(const FAcDungeonMapObservation& Observation);
	void RecordExploration(const FAcDungeonMapObservation& Observation, bool bWasInEnclosedCell);
	/** The glimpsed cells, again: those new in the same area are revealed. */
	void RefreshGlimpsed();
	void RecordReveal(uint32 Landblock, uint16 Cell, bool bWasGlimpsed);
	/**
	 * ADR 0058 section 6: forgets a remembered door or landmark the server removed. One in the player's cell or a cell
	 * joined to it (cells whose objects the client is always sent) that the client has not published for
	 * ForgetAfterSeconds of complete observations there is gone. True when the record changed.
	 */
	bool ForgetGone(const FAcDungeonMapObservation& Observation);
	enum class EExplorationSave : uint8
	{
		/** In play: on a worker, once the save interval passed. */
		WhenDue,
		/** In play: on a worker, now (the player left a dungeon). */
		Now,
		/** The files are written when this returns (a switch, log-off, shutdown). */
		NowAndWait,
	};
	/** Writes the exploration when it changed since the last write, and retries the set-aside stores. */
	void FlushExploration(EExplorationSave When);
	/** The exploration is dirty again when its write on a worker failed. */
	void FinishExplorationSave(bool bWait);
	/** Loads the player's exploration, or takes back its own store if a failed write set it aside. */
	void AcquireExploration(uint32 PlayerIid);
	/** Before the store changes owner (another player or account): flush it, and set it aside unsaved if that failed. */
	void ReleaseExploration();

	void FinishBuild(uint32 Landblock, uint16 StartCell, FAreaPtr Area, double Milliseconds);
	FAreaPtr FindCached(uint32 Landblock, uint16 Cell) const;

	/** Most recent first; a dungeon hop rarely needs more than the last few. */
	TArray<FAreaPtr> Cache;
	FAreaPtr Current;
	bool bPreviewing = false;
	/** Whether the build in flight answered a preview's request. */
	bool bBuildForPreview = false;
	FVector Position{FVector::ZeroVector};
	uint32 PlayerLandblock = 0;
	uint16 PlayerCell = 0;
	bool bHeadingValid = false;
	float HeadingDegrees = 0.0f;
	uint32 WantedLandblock = 0;
	uint16 WantedCell = 0;
	bool bWanted = false;
	bool bRequestTaken = false;
	bool bBuildInFlight = false;
	uint64 GeometryRevision = 0;
	uint64 BuildGeometryRevision = 0;
	/** Set by Shutdown: a build's completion queued to the game thread after it changes nothing. */
	bool bShutDown = false;
	uint32 FailedLandblock = 0;
	uint16 FailedCell = 0;
	double FailedAtSeconds = -1.0;
	double LastBuildMilliseconds = 0.0;
	TArray<TFuture<void>> Builds;

	TMultiMap<uint32, FAcDungeonName> Names;
	TMap<uint64, int32> ViewZooms;
	/** A remembered door or landmark the client is not showing where it should: since when (Observation.Seconds). */
	TMap<FString, double> MissingSince;
	/** When ForgetGone last saw a complete observation: a gap longer than ForgetGapSeconds restarts every wait. */
	double LastSightingsSeconds = -1.0;
	FAcDungeonExplorationStore Exploration;
	/**
	 * Earlier characters' (or accounts') stores whose last write failed: retried until they save. One per
	 * file at most (a returning character takes its own back), so it never drops pending progress.
	 */
	TArray<FAcDungeonExplorationStore> UnsavedExploration;
	double LastUnsavedRetrySeconds = 0.0;
	FString ExplorationDiagnostic;
	bool bExplorationLoaded = false;
	bool bExplorationDirty = false;
	bool bInEnclosedCell = false;
	double LastExplorationSaveSeconds = 0.0;
	TSet<uint16> Glimpsed;
	FAreaPtr GlimpsedArea;
	bool bGlimpsedStale = true;
	/** Per landblock: the session's reveals (the stored exploration has none: what was explored before just shows). */
	TMap<uint32, TMap<uint16, FAcDungeonReveal>> Reveals;
	uint64 RevealCount = 0;
	TMap<TPair<uint64, int32>, uint64> MapRevealsShown;
};
