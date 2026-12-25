#include "AcDungeonMapService.h"

#include "AcDungeonMap.h"
#include "AcBridgeLog.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MattekarMapSubsystem.h"
#include "MattekarPlayerSettings.h"

static constexpr int32 CachedAreaCount = 4;
static constexpr double FailedBuildRetrySeconds = 5.0;
/** ADR 0058 section 4: at most one exploration write per this many seconds while new cells are visited. */
static constexpr double ExplorationSaveSeconds = 10.0;
/** ADR 0058 section 6: how long a remembered door or landmark beside the player must be missing before it is forgotten. */
static constexpr double ForgetAfterSeconds = 3.0;
/**
 * The longest pause between complete observations a wait survives. Frames the domain drops (an incoherent world, out of
 * world, a preview) never reach ForgetGone, so their gap is how it learns the watch was interrupted.
 */
static constexpr double ForgetGapSeconds = 0.5;

void UAcDungeonMapService::Observe(const FAcDungeonMapObservation& Observation)
{
	if (bShutDown || bPreviewing)
	{
		return; // a preview stands in for the world until it is cleared
	}
	if (!bExplorationLoaded || Observation.PlayerIid != Exploration.GetPlayerIid())
	{
		ReleaseExploration();
		AcquireExploration(Observation.PlayerIid);
		bExplorationLoaded = true;
		bGlimpsedStale = true;
		GlimpsedArea.Reset(); // another character's glimpses are not this one's reveals
		Reveals.Reset();
	}
	const bool bWasInEnclosedCell = bInEnclosedCell;
	bInEnclosedCell = Observation.bInEnclosedCell;
	ObserveArea(Observation);
	RecordExploration(Observation, bWasInEnclosedCell);
}

void UAcDungeonMapService::SetGeometryRevision(uint64 Revision)
{
	if (GeometryRevision == Revision)
	{
		return;
	}
	GeometryRevision = Revision;
	Cache.Reset();
	Current.Reset();
	GlimpsedArea.Reset();
	bGlimpsedStale = true;
	FailedAtSeconds = -1.0;
	bRequestTaken = false;
}

void UAcDungeonMapService::RecordExploration(const FAcDungeonMapObservation& Observation, bool bWasInEnclosedCell)
{
	if (Observation.bInEnclosedCell && Exploration.MarkVisited(Observation.Landblock, Observation.Cell))
	{
		bExplorationDirty = true;
		bGlimpsedStale = true;
		RecordReveal(Observation.Landblock, Observation.Cell, Current.IsValid() && Current->Landblock == Observation.Landblock &&
			Glimpsed.Contains(Observation.Cell));
	}
	if (Observation.bInEnclosedCell && Current.IsValid())
	{
		// ADR 0058 section 6: the doors the client shows in the player's area are remembered (seen, so known).
		for (const FAcDungeonDoorSighting& Sighting : Observation.Doors)
		{
			const uint16 Cell = static_cast<uint16>(Sighting.CellId & 0xFFFFu);
			if ((Sighting.CellId >> 16) != Current->Landblock || !Current->Cells.Contains(Cell))
			{
				continue;
			}
			FAcDungeonDoor Door;
			Door.Cell = Cell;
			Door.Position = Sighting.Position;
			Door.AngleDegrees = AcDungeonMap::WidthAngleDegrees(Sighting.Rotation);
			bExplorationDirty |= Exploration.RecordDoor(Current->Landblock, Door);
		}
		for (const FAcDungeonLandmarkSighting& Sighting : Observation.Landmarks)
		{
			const uint16 Cell = static_cast<uint16>(Sighting.CellId & 0xFFFFu);
			if ((Sighting.CellId >> 16) != Current->Landblock || !Current->Cells.Contains(Cell))
			{
				continue;
			}
			FAcDungeonLandmark Landmark;
			Landmark.Kind = Sighting.Kind;
			Landmark.Cell = Cell;
			Landmark.Position = Sighting.Position;
			Landmark.Name = Sighting.Name;
			Landmark.Destination = Sighting.Destination;
			bExplorationDirty |= Exploration.RecordLandmark(Current->Landblock, Landmark);
		}
		bExplorationDirty |= ForgetGone(Observation);
	}
	else
	{
		MissingSince.Reset();
	}
	if (Current != GlimpsedArea)
	{
		bGlimpsedStale = true;
	}
	if (bGlimpsedStale)
	{
		RefreshGlimpsed();
	}
	const bool bLeftDungeon = bWasInEnclosedCell && !Observation.bInEnclosedCell;
	FlushExploration(bLeftDungeon ? EExplorationSave::Now : EExplorationSave::WhenDue);
}

int32 UAcDungeonMapService::ForgetExploration(bool bEverywhere)
{
	if (bPreviewing || !bExplorationLoaded || (!bEverywhere && !Current.IsValid()))
	{
		return INDEX_NONE;
	}
	const int32 Forgotten = bEverywhere ? Exploration.ForgetAll() :
		Exploration.ForgetCells(Current->Landblock, TSet<uint16>(Current->Cells));
	MissingSince.Reset();
	bGlimpsedStale = true;
	Glimpsed.Reset(); // the glimpses that come back are reveals again, and fade in
	bExplorationDirty = true;
	FlushExploration(EExplorationSave::NowAndWait);
	return Forgotten;
}

void UAcDungeonMapService::RefreshGlimpsed()
{
	const TSet<uint16>* Visited = Current.IsValid() ? Exploration.FindVisited(Current->Landblock) : nullptr;
	TSet<uint16> Now = Visited ? AcDungeonMap::FindGlimpsed(*Current, *Visited) : TSet<uint16>();
	if (Current.IsValid() && Current == GlimpsedArea)
	{
		// A doorway newly in view: its room fades in dashed. A new area's glimpses were there when it was built.
		for (const uint16 Cell : Now)
		{
			if (!Glimpsed.Contains(Cell))
			{
				RecordReveal(Current->Landblock, Cell, false);
			}
		}
	}
	Glimpsed = MoveTemp(Now);
	GlimpsedArea = Current;
	bGlimpsedStale = false;
}

void UAcDungeonMapService::RecordReveal(uint32 Landblock, uint16 Cell, bool bWasGlimpsed)
{
	Reveals.FindOrAdd(Landblock).Add(Cell, { ++RevealCount, bWasGlimpsed });
}

void UAcDungeonMapService::InterruptSightings()
{
	MissingSince.Reset();
	LastSightingsSeconds = -1.0;
}

bool UAcDungeonMapService::ForgetGone(const FAcDungeonMapObservation& Observation)
{
	const bool bContinuous = LastSightingsSeconds >= 0.0 && Observation.Seconds - LastSightingsSeconds <= ForgetGapSeconds &&
		Observation.Seconds >= LastSightingsSeconds;
	if (!Observation.bSightingsComplete || !bContinuous)
	{
		MissingSince.Reset(); // a gap in what the client showed: whatever was missing must be missed afresh
	}
	if (!Observation.bSightingsComplete)
	{
		LastSightingsSeconds = -1.0;
		return false;
	}
	LastSightingsSeconds = Observation.Seconds;
	const uint32 Landblock = Current->Landblock;
	TSet<uint16> Watched = { Observation.Cell };
	if (const TArray<uint16>* Joined = Current->Neighbours.Find(Observation.Cell))
	{
		Watched.Append(*Joined);
	}
	const auto Shown = [&Observation, Landblock](const FVector& Position, int32 Kind)
	{
		const auto Near = [&Position](const FVector& Seen) { return FVector::Dist(Seen, Position) <= FAcDungeonExplorationStore::SameDoorMetres; };
		if (Kind < 0)
		{
			return Observation.Doors.ContainsByPredicate([&](const FAcDungeonDoorSighting& Sighting)
			{
				return (Sighting.CellId >> 16) == Landblock && Near(Sighting.Position);
			});
		}
		return Observation.Landmarks.ContainsByPredicate([&](const FAcDungeonLandmarkSighting& Sighting)
		{
			return (Sighting.CellId >> 16) == Landblock && static_cast<int32>(Sighting.Kind) == Kind && Near(Sighting.Position);
		});
	};
	// Each remembered one where the player can see: present resets its clock, missing long enough forgets it.
	TSet<FString> Considered;
	TArray<TPair<int32, FVector>> Gone;
	const auto Consider = [&](uint16 Cell, const FVector& Position, int32 Kind)
	{
		if (!Watched.Contains(Cell))
		{
			return;
		}
		const FString Key = FString::Printf(TEXT("%04X:%d:%.2f:%.2f:%.2f"), Landblock, Kind, Position.X, Position.Y, Position.Z);
		Considered.Add(Key);
		if (Shown(Position, Kind))
		{
			MissingSince.Remove(Key);
			return;
		}
		const double Since = MissingSince.FindOrAdd(Key, Observation.Seconds);
		if (Observation.Seconds - Since >= ForgetAfterSeconds)
		{
			Gone.Add({Kind, Position});
			MissingSince.Remove(Key);
		}
	};
	if (const TArray<FAcDungeonDoor>* Doors = Exploration.FindDoors(Landblock))
	{
		for (const FAcDungeonDoor& Door : *Doors)
		{
			Consider(Door.Cell, Door.Position, -1);
		}
	}
	if (const TArray<FAcDungeonLandmark>* Landmarks = Exploration.FindLandmarks(Landblock))
	{
		for (const FAcDungeonLandmark& Landmark : *Landmarks)
		{
			Consider(Landmark.Cell, Landmark.Position, static_cast<int32>(Landmark.Kind));
		}
	}
	// A clock runs only while the player keeps watching: leaving the cells restarts it.
	for (auto It = MissingSince.CreateIterator(); It; ++It)
	{
		if (!Considered.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
	bool bChanged = false;
	for (const TPair<int32, FVector>& Thing : Gone)
	{
		bChanged |= Thing.Key < 0 ? Exploration.ForgetDoor(Landblock, Thing.Value) :
			Exploration.ForgetLandmark(Landblock, static_cast<EAcDungeonLandmarkKind>(Thing.Key), Thing.Value);
	}
	return bChanged;
}

void UAcDungeonMapService::ReleaseExploration()
{
	FlushExploration(EExplorationSave::NowAndWait);
	if (!bExplorationDirty)
	{
		return;
	}
	// Its write failed: keep it, with its own player and path, so a later flush can still save it.
	UnsavedExploration.Add(MoveTemp(Exploration));
	Exploration = FAcDungeonExplorationStore();
	bExplorationDirty = false;
}

void UAcDungeonMapService::AcquireExploration(uint32 PlayerIid)
{
	const FString Path = FAcDungeonExplorationStore::ResolvePath(PlayerIid);
	const int32 Unsaved = Path.IsEmpty() ? INDEX_NONE : UnsavedExploration.IndexOfByPredicate(
		[&Path, PlayerIid](const FAcDungeonExplorationStore& Store)
		{
			return Store.GetPlayerIid() == PlayerIid && Store.GetPath() == Path;
		});
	if (Unsaved != INDEX_NONE)
	{
		// Its newest cells never reached the file: carry on from memory, still to be written.
		Exploration = MoveTemp(UnsavedExploration[Unsaved]);
		UnsavedExploration.RemoveAt(Unsaved);
		bExplorationDirty = true;
		return;
	}
	Exploration.Load(PlayerIid, ExplorationDiagnostic);
	if (!ExplorationDiagnostic.IsEmpty())
	{
		UE_LOG(LogAcUi, Display, TEXT("AC_DUNGEON_EXPLORATION %s"), *ExplorationDiagnostic);
	}
}

static void LogExplorationSave(const FString& Diagnostic)
{
	if (!Diagnostic.IsEmpty())
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_DUNGEON_EXPLORATION save: %s"), *Diagnostic);
	}
}

void UAcDungeonMapService::FinishExplorationSave(bool bWait)
{
	if (const TOptional<FAcBackgroundSave::FResult> Result = Exploration.TakeBackgroundSave(bWait))
	{
		bExplorationDirty |= !Result->bSaved;
		LogExplorationSave(Result->Diagnostic);
	}
}

void UAcDungeonMapService::FlushExploration(EExplorationSave When)
{
	const bool bWait = When == EExplorationSave::NowAndWait;
	const double Now = FPlatformTime::Seconds();
	FinishExplorationSave(bWait);
	if (!UnsavedExploration.IsEmpty() && (bWait || Now - LastUnsavedRetrySeconds >= ExplorationSaveSeconds))
	{
		LastUnsavedRetrySeconds = Now;
		UnsavedExploration.RemoveAll([bWait](FAcDungeonExplorationStore& Store)
		{
			const TOptional<FAcBackgroundSave::FResult> Result = Store.TakeBackgroundSave(bWait);
			if (Result && Result->bSaved)
			{
				return true; // a set-aside store no longer changes: that write had everything
			}
			if (bWait)
			{
				FString Diagnostic;
				return Store.Save(Diagnostic);
			}
			Store.SaveInBackground();
			return false;
		});
	}
	if (!bExplorationDirty || (When == EExplorationSave::WhenDue && Now - LastExplorationSaveSeconds < ExplorationSaveSeconds))
	{
		return; // between saves, a new cell (or a failed write) waits for the interval or a transition
	}
	if (Exploration.IsSavePending())
	{
		return; // still dirty: saved once that write ends
	}
	LastExplorationSaveSeconds = Now;
	if (!Exploration.IsWritable())
	{
		bExplorationDirty = false; // kept for the session; the store said why when it loaded
		return;
	}
	// A failed write stays pending: the save interval, leaving the dungeon, logout or shutdown tries again.
	if (!bWait)
	{
		Exploration.SaveInBackground();
		bExplorationDirty = false; // FinishExplorationSave says so if the write fails
		return;
	}
	FString Diagnostic;
	bExplorationDirty = !Exploration.Save(Diagnostic);
	LogExplorationSave(Diagnostic);
}

void UAcDungeonMapService::ObserveArea(const FAcDungeonMapObservation& Observation)
{
	if (!Observation.bInEnclosedCell)
	{
		Current.Reset();
		bWanted = false;
		return;
	}
	Position = Observation.Position;
	PlayerLandblock = Observation.Landblock;
	PlayerCell = Observation.Cell;
	bHeadingValid = Observation.bHeadingValid;
	HeadingDegrees = Observation.HeadingDegrees;
	if (Current.IsValid() && Current->Contains(Observation.Landblock, Observation.Cell))
	{
		return;
	}
	Current = FindCached(Observation.Landblock, Observation.Cell);
	if (Current.IsValid())
	{
		bWanted = false;
		return;
	}
	const bool bRecentlyFailed = FailedAtSeconds >= 0.0 && FailedLandblock == Observation.Landblock &&
		FailedCell == Observation.Cell && FPlatformTime::Seconds() - FailedAtSeconds < FailedBuildRetrySeconds;
	const bool bSameRequest = bWanted && WantedLandblock == Observation.Landblock && WantedCell == Observation.Cell;
	if (bRecentlyFailed || bSameRequest)
	{
		return;
	}
	bWanted = true;
	bRequestTaken = false;
	WantedLandblock = Observation.Landblock;
	WantedCell = Observation.Cell;
}

bool UAcDungeonMapService::TakeBuildRequest(uint32& OutLandblock, uint16& OutCell)
{
	if (!bWanted || bRequestTaken || bBuildInFlight)
	{
		return false;
	}
	bRequestTaken = true;
	OutLandblock = WantedLandblock;
	OutCell = WantedCell;
	return true;
}

void UAcDungeonMapService::Build(uint32 Landblock, uint16 StartCell, TArray<TPair<uint32, FAcEnvCell>>&& Cells)
{
	if (bShutDown)
	{
		return;
	}
	bBuildInFlight = true;
	bBuildForPreview = bPreviewing;
	BuildGeometryRevision = GeometryRevision;
	TWeakObjectPtr<UAcDungeonMapService> WeakThis(this);
	Builds.RemoveAll([](const TFuture<void>& Task) { return Task.IsReady(); });
	Builds.Add(Async(EAsyncExecution::ThreadPool,
		[WeakThis, Landblock, StartCell, Cells = MoveTemp(Cells)]() mutable
	{
		const double Start = FPlatformTime::Seconds();
		TMap<uint32, FAcEnvCell> ByCell;
		ByCell.Reserve(Cells.Num());
		for (TPair<uint32, FAcEnvCell>& Cell : Cells)
		{
			ByCell.Add(Cell.Key, MoveTemp(Cell.Value));
		}
		FAreaPtr Area = MakeShared<const FAcDungeonMapArea, ESPMode::ThreadSafe>(
			AcDungeonMap::Build(Landblock, ByCell, StartCell));
		const double Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Landblock, StartCell, Area, Milliseconds]()
		{
			if (UAcDungeonMapService* Service = WeakThis.Get())
			{
				Service->FinishBuild(Landblock, StartCell, Area, Milliseconds);
			}
		});
	}));
}

void UAcDungeonMapService::BuildFailed(uint32 Landblock, uint16 StartCell)
{
	FailedLandblock = Landblock;
	FailedCell = StartCell;
	FailedAtSeconds = FPlatformTime::Seconds();
	if (bWanted && WantedLandblock == Landblock && WantedCell == StartCell)
	{
		bWanted = false;
	}
}

void UAcDungeonMapService::FinishBuild(uint32 Landblock, uint16 StartCell, FAreaPtr Area, double Milliseconds)
{
	if (bShutDown)
	{
		return;
	}
	bBuildInFlight = false;
	if (BuildGeometryRevision != GeometryRevision)
	{
		bRequestTaken = false;
		return;
	}
	LastBuildMilliseconds = Milliseconds;
	if (!Area.IsValid() || Area->Cells.IsEmpty())
	{
		if (bBuildForPreview != bPreviewing)
		{
			// A preview began or ended while it built: its failure must not cancel or hold back the request
			// made since (the same cell, asked again), which gets its own build.
			bRequestTaken = false;
			return;
		}
		BuildFailed(Landblock, StartCell);
		return;
	}
	Cache.Insert(Area, 0);
	if (Cache.Num() > CachedAreaCount)
	{
		Cache.SetNum(CachedAreaCount);
	}
	if (bWanted && Area->Contains(WantedLandblock, WantedCell))
	{
		Current = Area;
		bWanted = false;
		return;
	}
	// The player moved on to a cell this area does not hold while it built: build that one next.
	bRequestTaken = false;
}

UAcDungeonMapService::FAreaPtr UAcDungeonMapService::FindCached(uint32 Landblock, uint16 Cell) const
{
	for (const FAreaPtr& Area : Cache)
	{
		if (Area->Contains(Landblock, Cell))
		{
			return Area;
		}
	}
	return nullptr;
}

void UAcDungeonMapService::HandleAccountScopeChanged()
{
	// The lobby's login changed the account: write the old account's exploration where it came from, and
	// load the next player's from the new account's folder even when the player iid is the same.
	ReleaseExploration();
	bExplorationLoaded = false;
}

void UAcDungeonMapService::ClearPosition()
{
	InterruptSightings();
	if (bPreviewing)
	{
		return;
	}
	// Called every frame out of world: forced once, as the player leaves; rate-limited after that.
	FlushExploration(bInEnclosedCell || Current.IsValid() ? EExplorationSave::NowAndWait : EExplorationSave::WhenDue);
	bInEnclosedCell = false;
	Current.Reset();
	bWanted = false;
}

void UAcDungeonMapService::Shutdown()
{
	FlushExploration(EExplorationSave::NowAndWait);
	bShutDown = true;
	for (TFuture<void>& Task : Builds)
	{
		Task.Wait();
	}
	Builds.Reset();
	bBuildInFlight = false;
	Cache.Reset();
	Current.Reset();
	bWanted = false;
}

void UAcDungeonMapService::SetPreview(uint32 Landblock, uint16 Cell, const FVector& PreviewPosition, float PreviewHeading)
{
	if (bShutDown)
	{
		return;
	}
	if (!bPreviewing)
	{
		FlushExploration(EExplorationSave::NowAndWait); // the pose stands in for the player: what the player explored is saved first
	}
	bPreviewing = true;
	bInEnclosedCell = true;
	FAcDungeonMapObservation Observation;
	Observation.bInEnclosedCell = true;
	Observation.Landblock = Landblock;
	Observation.Cell = Cell;
	Observation.Position = PreviewPosition;
	Observation.bHeadingValid = true;
	Observation.HeadingDegrees = PreviewHeading;
	ObserveArea(Observation);
}

void UAcDungeonMapService::ClearPreview()
{
	if (!bPreviewing)
	{
		return;
	}
	bPreviewing = false;
	bInEnclosedCell = false;
	Current.Reset();
	bWanted = false; // the next frame's observation says where the player really is
}

static uint64 ViewZoomKey(const FAcDungeonMapArea& Area)
{
	uint16 Lowest = TNumericLimits<uint16>::Max();
	for (const uint16 Cell : Area.Cells)
	{
		Lowest = FMath::Min(Lowest, Cell);
	}
	return (static_cast<uint64>(Area.Landblock) << 16) | Lowest;
}

int32 UAcDungeonMapService::FindViewZoom(const FAcDungeonMapArea& Area) const
{
	const int32* Step = ViewZooms.Find(ViewZoomKey(Area));
	return Step ? *Step : INDEX_NONE;
}

void UAcDungeonMapService::RememberViewZoom(const FAcDungeonMapArea& Area, int32 ZoomStep)
{
	ViewZooms.Add(ViewZoomKey(Area), ZoomStep);
}

uint64 UAcDungeonMapService::GetMapRevealsShown(const FAcDungeonMapArea& Area, int32 Level) const
{
	const uint64* Count = MapRevealsShown.Find(TPair<uint64, int32>(ViewZoomKey(Area), Level));
	return Count ? *Count : 0;
}

void UAcDungeonMapService::SetMapRevealsShown(const FAcDungeonMapArea& Area, int32 Level, uint64 Count)
{
	MapRevealsShown.Add(TPair<uint64, int32>(ViewZoomKey(Area), Level), Count);
}

uint64 UAcDungeonMapService::GetAreaKey(const FAcDungeonMapArea& Area)
{
	return ViewZoomKey(Area);
}

bool UAcDungeonMapService::GetPlayerPlace(uint32& OutLandblock, uint16& OutCell, FVector& OutPosition) const
{
	if (bPreviewing || !Current.IsValid() || !Current->Contains(PlayerLandblock, PlayerCell))
	{
		return false;
	}
	OutLandblock = PlayerLandblock;
	OutCell = PlayerCell;
	OutPosition = Position;
	return true;
}

bool UAcDungeonMapService::GetView(FAcDungeonMapView& OutView) const
{
	if (!Current.IsValid())
	{
		return false;
	}
	OutView.Area = Current;
	OutView.Position = Position;
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	if (bPreviewing)
	{
		OutView.bRevealAll = true; // a pose has no exploration of its own
	}
	else
	{
		OutView.Visited = Exploration.FindVisited(Current->Landblock);
		OutView.Glimpsed = &Glimpsed;
		OutView.Doors = Exploration.FindDoors(Current->Landblock);
		OutView.Landmarks = Exploration.FindLandmarks(Current->Landblock);
		OutView.Reveals = Reveals.Find(Current->Landblock);
		OutView.RevealCount = RevealCount;
		OutView.bRevealAll = Settings && Settings->GetDungeonMapRevealAll();
	}
	OutView.bHeadingValid = bHeadingValid;
	OutView.HeadingDegrees = HeadingDegrees;
	OutView.PlayerLevel = AcDungeonMap::FindLevel(*Current, static_cast<float>(Position.Z));
	return true;
}

FString UAcDungeonMapService::Describe() const
{
	const TSet<uint16>* Visited = Current.IsValid() ? Exploration.FindVisited(Current->Landblock) : nullptr;
	FString Text = FString::Printf(TEXT("cached=%d last_build_ms=%.1f explored=%d glimpsed=%d saved=%d"), Cache.Num(),
		LastBuildMilliseconds, Visited ? Visited->Num() : 0, Glimpsed.Num(), Exploration.IsWritable() ? 1 : 0);
	if (bPreviewing)
	{
		Text += TEXT(" preview=1");
	}
	if (bWanted)
	{
		Text += FString::Printf(TEXT(" wanted=%04X%04X taken=%d"), WantedLandblock, WantedCell, bRequestTaken ? 1 : 0);
	}
	if (!Current.IsValid())
	{
		return Text + TEXT(" area=none");
	}
	return Text + FString::Printf(TEXT(" area=%04X start=%04X cells=%d floors=%d walls=%d shafts=%d player=[%.2f,%.2f,%.2f]"),
		Current->Landblock, Current->StartCell, Current->Cells.Num(), Current->Floors.Num(), Current->Walls.Num(),
		Current->Shafts.Num(), Position.X, Position.Y, Position.Z);
}

// An optional whole-number field: absent keeps OutValue; present but not a whole number is false (a malformed bound
// must not widen a narrow entry to the whole landblock).
static bool ReadOptionalCell(const FJsonObject& Entry, const TCHAR* Field, int32& OutValue)
{
	const TSharedPtr<FJsonValue> Value = Entry.TryGetField(Field);
	if (!Value.IsValid())
	{
		return true;
	}
	double Number = 0.0;
	// The type check matters: a JSON string's TryGetNumber parses "512" as a number.
	if (Value->Type != EJson::Number || !Value->TryGetNumber(Number) || Number != FMath::FloorToDouble(Number) || Number < 0.0 || Number > 65535.0)
	{
		return false;
	}
	OutValue = static_cast<int32>(Number);
	return true;
}

bool UAcDungeonMapService::ParseNames(const FString& Json, TMultiMap<uint32, FAcDungeonName>& OutNames, FString& OutError)
{
	OutNames.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	FString Schema;
	const TArray<TSharedPtr<FJsonValue>>* Entries = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetStringField(TEXT("schema"), Schema) ||
		Schema != TEXT("mattekar.dungeon-names.v1") || !Root->TryGetArrayField(TEXT("entries"), Entries))
	{
		OutError = TEXT("not a mattekar.dungeon-names.v1 document");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& Value : *Entries)
	{
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		FString Word;
		FAcDungeonName Name;
		if (!Value.IsValid() || !Value->TryGetObject(Entry) || !(*Entry)->TryGetStringField(TEXT("landblock"), Word) ||
			!(*Entry)->TryGetStringField(TEXT("name"), Name.Name) || Name.Name.IsEmpty() || Word.Len() != 6 ||
			!Word.StartsWith(TEXT("0x"), ESearchCase::CaseSensitive))
		{
			OutError = TEXT("an entry is missing its landblock or name");
			return false;
		}
		int32 First = Name.First;
		int32 Last = Name.Last;
		if (!ReadOptionalCell(**Entry, TEXT("first_cell"), First) || !ReadOptionalCell(**Entry, TEXT("last_cell"), Last) ||
			First < 0x0100 || Last > 0xFFFD || First > Last)
		{
			OutError = FString::Printf(TEXT("%s has a cell range out of bounds"), *Word);
			return false;
		}
		Name.First = static_cast<uint16>(First);
		Name.Last = static_cast<uint16>(Last);
		// A shared landblock's dungeon names a cell of its area instead (never with a range).
		if (const TSharedPtr<FJsonValue> CellsValue = (*Entry)->TryGetField(TEXT("cells")); CellsValue.IsValid())
		{
			const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
			if ((*Entry)->HasField(TEXT("first_cell")) || (*Entry)->HasField(TEXT("last_cell")) ||
				!CellsValue->TryGetArray(Cells) || Cells->IsEmpty() || Cells->Num() > 16)
			{
				OutError = FString::Printf(TEXT("%s has cells that are not a list of 1 to 16, or a range beside them"), *Word);
				return false;
			}
			for (const TSharedPtr<FJsonValue>& CellValue : *Cells)
			{
				double Number = 0.0;
				if (!CellValue.IsValid() || CellValue->Type != EJson::Number || !CellValue->TryGetNumber(Number) ||
					Number != FMath::FloorToDouble(Number) || Number < 256.0 || Number > 65533.0)
				{
					OutError = FString::Printf(TEXT("%s has a cell out of bounds"), *Word);
					return false;
				}
				Name.Cells.Add(static_cast<uint16>(Number));
			}
		}
		OutNames.Add(FParse::HexNumber(*Word.RightChop(2)), MoveTemp(Name));
	}
	return true;
}

void UAcDungeonMapService::LoadNames()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AcBridge"));
	const FString Path = Plugin ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Map"),
		TEXT("dungeon_names_v1.json")) : FString();
	FString Json;
	FString Error;
	if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path) || !ParseNames(Json, Names, Error))
	{
		UE_LOG(LogAcUi, Warning, TEXT("AC_DUNGEON_NAMES unavailable (%s): dungeons take their fallback titles"),
			Error.IsEmpty() ? TEXT("no table") : *Error);
		Names.Reset();
	}
}

FString UAcDungeonMapService::FindDungeonName(uint32 Landblock, uint16 Cell, const TSet<uint16>* AreaCells) const
{
	const FAcDungeonName* Best = nullptr;
	for (auto It = Names.CreateConstKeyIterator(Landblock); It; ++It)
	{
		const FAcDungeonName& Candidate = It.Value();
		if (!Candidate.Cells.IsEmpty())
		{
			// A shared landblock's dungeon: its own name wherever its area is the player's.
			if (AreaCells && Candidate.Cells.ContainsByPredicate([AreaCells](uint16 Seed) { return AreaCells->Contains(Seed); }))
			{
				return Candidate.Name;
			}
			continue;
		}
		if (Cell >= Candidate.First && Cell <= Candidate.Last &&
			(!Best || Candidate.Last - Candidate.First < Best->Last - Best->First))
		{
			Best = &Candidate;
		}
	}
	return Best ? Best->Name : FString();
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonMapCommand(
	TEXT("ac.DungeonMap"),
	TEXT("ADR 0058: describe the dungeon map the radar draws (the player's enclosed area, its build time). "
		"'preview <cell id, hex> <x> <y> <z> [heading]' poses the player in that dungeon cell for the UI gallery, "
		"'preview clear' ends it; 'cells' lists each level floor's middle by cell and the doors remembered; "
		"'forget' starts the dungeon you stand in unexplored again ('forget all': every dungeon of this character)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
	{
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UMattekarMapSubsystem* Map = GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		UAcDungeonMapService* Service = Map ? Map->GetDungeonMaps() : nullptr;
		if (!Service)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_DUNGEON_MAP unavailable (no play session)"));
			return;
		}
		if (Arguments.Num() >= 1 && Arguments[0].Equals(TEXT("forget"), ESearchCase::IgnoreCase))
		{
			const bool bEverywhere = Arguments.Num() == 2 && Arguments[1].Equals(TEXT("all"), ESearchCase::IgnoreCase);
			if (Arguments.Num() > 2 || (Arguments.Num() == 2 && !bEverywhere))
			{
				Output.Logf(ELogVerbosity::Error, TEXT("AC_DUNGEON_MAP forget: no argument (this dungeon), or all"));
				return;
			}
			const int32 Forgotten = Service->ForgetExploration(bEverywhere);
			if (Forgotten == INDEX_NONE)
			{
				Output.Logf(ELogVerbosity::Error, TEXT("AC_DUNGEON_MAP forget: %s"),
					bEverywhere ? TEXT("no exploration loaded (or a preview)") : TEXT("not in a dungeon (or a preview)"));
				return;
			}
			Output.Logf(TEXT("AC_DUNGEON_MAP forget: %d explored cell(s) forgotten%s"), Forgotten,
				bEverywhere ? TEXT(" in every dungeon") : TEXT(" in this dungeon"));
			return;
		}
		if (Arguments.Num() >= 1 && Arguments[0].Equals(TEXT("preview"), ESearchCase::IgnoreCase))
		{
			if (Arguments.Num() == 2 && Arguments[1].Equals(TEXT("clear"), ESearchCase::IgnoreCase))
			{
				Service->ClearPreview();
			}
			else if (Arguments.Num() == 5 || Arguments.Num() == 6)
			{
				const uint32 CellId = FParse::HexNumber(*Arguments[1]);
				const uint16 Cell = static_cast<uint16>(CellId & 0xFFFFu);
				if (Cell < 0x0100 || Cell > 0xFFFD)
				{
					Output.Logf(ELogVerbosity::Error, TEXT("AC_DUNGEON_MAP preview: %s is not a dungeon cell"), *Arguments[1]);
					return;
				}
				const FVector Position(FCString::Atod(*Arguments[2]), FCString::Atod(*Arguments[3]), FCString::Atod(*Arguments[4]));
				const float Heading = Arguments.Num() == 6 ? FCString::Atof(*Arguments[5]) : 0.0f;
				Service->SetPreview(CellId >> 16, Cell, Position, Heading);
			}
			else
			{
				Output.Logf(ELogVerbosity::Error, TEXT("AC_DUNGEON_MAP preview: <cell id, hex> <x> <y> <z> [heading], or clear"));
				return;
			}
		}
		FAcDungeonMapView View;
		if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("cells"), ESearchCase::IgnoreCase) && Service->GetView(View))
		{
			// Each level floor's middle, by cell, and the doors remembered: where to stand (an @teleloc) to look around.
			for (const FAcDungeonMapFloor& Floor : View.Area->Floors)
			{
				if (!Floor.bSloped && Floor.Points.Num() >= 3)
				{
					FVector2f Middle = FVector2f::ZeroVector;
					for (const FVector2f& Point : Floor.Points)
					{
						Middle += Point / static_cast<float>(Floor.Points.Num());
					}
					Output.Logf(TEXT("AC_DUNGEON_CELL 0x%04X%04X %.2f %.2f %.3f level=%d"), View.Area->Landblock, Floor.Cell, Middle.X,
						Middle.Y, Floor.MaxZ + 0.005f, Floor.Level);
				}
			}
			for (const FAcDungeonMapFloor& Floor : View.Area->Floors)
			{
				if (Floor.bSloped)
				{
					Output.Logf(TEXT("AC_DUNGEON_SLOPE %04X rise=%.2f"), Floor.Cell, Floor.MaxZ - Floor.MinZ);
				}
			}
			for (const FAcDungeonMapShaft& Shaft : View.Area->Shafts)
			{
				FVector2f Middle = FVector2f::ZeroVector;
				for (const FVector2f& Point : Shaft.Points)
				{
					Middle += Point / static_cast<float>(Shaft.Points.Num());
				}
				Output.Logf(TEXT("AC_DUNGEON_SHAFT %04X-%04X [%.2f,%.2f] z=%.2f size=%.2f"), Shaft.Cell, Shaft.OtherCell, Middle.X, Middle.Y,
					Shaft.Z, FVector2f::Distance(Shaft.Points[0], Shaft.Points[2]));
			}
			for (const FAcDungeonDoor& Door : View.Doors ? *View.Doors : TArray<FAcDungeonDoor>())
			{
				Output.Logf(TEXT("AC_DUNGEON_DOOR %04X [%.2f,%.2f,%.2f] angle=%.1f"), Door.Cell, Door.Position.X, Door.Position.Y,
					Door.Position.Z, Door.AngleDegrees);
			}
			for (const FAcDungeonLandmark& Landmark : View.Landmarks ? *View.Landmarks : TArray<FAcDungeonLandmark>())
			{
				const TCHAR* Kind = Landmark.Kind == EAcDungeonLandmarkKind::Portal ? TEXT("portal") :
					Landmark.Kind == EAcDungeonLandmarkKind::Lifestone ? TEXT("lifestone") : TEXT("switch");
				Output.Logf(TEXT("AC_DUNGEON_LANDMARK %s %04X [%.2f,%.2f,%.2f] name=\"%s\" destination=\"%s\""), Kind, Landmark.Cell,
					Landmark.Position.X, Landmark.Position.Y, Landmark.Position.Z, *Landmark.Name, *Landmark.Destination);
			}
			return;
		}
		Output.Logf(TEXT("AC_DUNGEON_MAP %s"), *Service->Describe());
	}));
