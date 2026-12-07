// ac.DungeonCoverage <run id>: the native half of tools.world_art.audit_dungeon_coverage
// (docs/dungeon-coverage-audit.md). The caller picks representative cells of a finish set and names
// each one's portal neighbours. Here they are built in batches where they stand, through the
// streamer's normal path (SetProbeEnvCells), so every kit, recipe, family and light rule that would
// run in play runs. Once a batch has settled, each cell's row says what its shell draws and how it is
// lit. A request may also name the server objects placed in its cell (#4727): the row then says which Remastered
// owner takes each one there (AcServerObjectOwner), or that it keeps its retail art. Editor only.
#if WITH_EDITOR
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonDressing.h"
#include "AcPrefabLightService.h"
#include "AcServerObjectOwner.h"
#include "AcWorldStreamer.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "Util/AcFrameMath.h"

/** Cells built per batch, before their neighbours. */
static constexpr int32 CoverageBatchCells = 24;
/** A built cell's presentation applies on its components' ticks, and a deferred cell is dressed again. */
static constexpr double CoverageSettleSeconds = 2.0;
/**
 * A batch reports what it has, its unsettled cells marked, once the streamer has built no cell at all for this long,
 * or after the cap. It shares the build budget with the player's own surroundings, which can stream for minutes.
 */
static constexpr double CoverageBatchTimeoutSeconds = 90.0;
static constexpr double CoverageBatchCapSeconds = 600.0;

namespace
{
/** A server object placed in a requested cell: its guid, Setup and landblock-local position (AC metres). */
struct FServerObject
{
	uint32 Guid = 0;
	uint32 Setup = 0;
	FVector Origin = FVector::ZeroVector;
};

struct FCoverageRequest
{
	uint32 Cell = 0;
	TArray<uint32> Neighbours;
	TArray<FServerObject> Objects;
};

struct FCoverageJob
{
	FString Prefix;
	TWeakObjectPtr<UAcWorldStreamer> Streamer;
	TArray<FCoverageRequest> Requests;
	int32 Next = 0;
	TArray<int32> Batch;
	double BatchStart = 0.0;
	/** When the streamer last finished building a cell (any cell), and its build count then. */
	double LastProgress = 0.0;
	uint64 LastBuildCount = 0;
	/** The streamer's session the job started in; a bridge loss ends it. */
	uint32 Session = 0;
	/** When each batch cell was first seen built, and the shell actor it was built with. */
	struct FRealized
	{
		TWeakObjectPtr<const AActor> Shell;
		double At = 0.0;
	};
	TMap<uint32, FRealized> RealizedAt;
	TArray<FString> Rows;
	FTSTicker::FDelegateHandle Ticker;
};
}

static TUniquePtr<FCoverageJob> GCoverageJob;
static const TCHAR* CoverageHeader = TEXT("cell,built,settled,shell_drawn,replaced,restyled,pieces,fixtures,shell_lights,retail_lights,")
	TEXT("retail_visible,light_rooms,slots,lit_slots,suppressed_slots,blocked_slots,not_needed_slots,reached_by,surfaces,room_lit_slots,server");
static constexpr int32 CoverageColumns = 21;

static FString Hex(uint32 Value)
{
	return FString::Printf(TEXT("%08X"), Value);
}

/** Each server object's owner where it stands, "guid=owner;...", "-" for one that keeps its retail art. */
static FString ServerOwners(const UAcWorldStreamer& Streamer, const FCoverageRequest& Request)
{
	const UWorld* World = Streamer.GetWorld();
	if (!World)
	{
		return FString();
	}
	const FVector Landblock(((Request.Cell >> 24) & 0xFF) * AcUtil::AcLandblockMeters,
		((Request.Cell >> 16) & 0xFF) * AcUtil::AcLandblockMeters, 0.0);
	TArray<FString> Owners;
	for (const FServerObject& Object : Request.Objects)
	{
		const FVector Location = AcUtil::AcWorldToUe(Landblock + Object.Origin, World);
		const TCHAR* Owner = AcServerObjectOwner::Find(*World, Object.Setup, Request.Cell, Location, Streamer);
		Owners.Add(FString::Printf(TEXT("%s=%s"), *Hex(Object.Guid), Owner ? Owner : TEXT("-")));
	}
	return FString::Join(Owners, TEXT(";"));
}

static FString CoverageRow(UAcWorldStreamer& Streamer, const FCoverageRequest& Request, bool bSettled)
{
	const uint32 Cell = Request.Cell;
	FAcEnvCellShellView Shell;
	if (!Streamer.DescribeEnvCellShell(Cell, Shell))
	{
		// Not built (or built without a shell): the remaining columns stay empty.
		TArray<FString> Columns{Hex(Cell), Streamer.IsEnvCellRealized(Cell) ? TEXT("1") : TEXT("0"), TEXT("0")};
		Columns.SetNum(CoverageColumns);
		return FString::Join(Columns, TEXT(","));
	}
	TArray<FString> Restyled;
	for (const FAcEnvCellShellView::FSlot& Slot : Shell.Slots)
	{
		if (!Slot.bNative)
		{
			Restyled.Add(FString::Printf(TEXT("%d:%08X=%s"), Slot.SurfaceIndex, Slot.Surface, *Slot.Material));
		}
	}
	const auto Counted = [](const TArray<FString>& Sorted)
	{
		TArray<FString> Out;
		for (int32 Index = 0; Index < Sorted.Num();)
		{
			int32 End = Index;
			while (End < Sorted.Num() && Sorted[End] == Sorted[Index]) { ++End; }
			Out.Add(FString::Printf(TEXT("%s*%d"), *Sorted[Index], End - Index));
			Index = End;
		}
		return FString::Join(Out, TEXT(";"));
	};
	// Each role of the retail shell as "covered/area" in square metres, precise enough for the audit's cutoffs; empty
	// when its triangles were unreadable.
	FString Surfaces;
	if (Shell.bCoverRead)
	{
		const auto Role = [](const TCHAR* Name, const FAcEnvCellShellView::FCover& Cover)
		{
			return FString::Printf(TEXT("%s=%.3f/%.3f"), Name, Cover.Covered, Cover.Area);
		};
		Surfaces = Role(TEXT("floor"), Shell.Floor) + TEXT(";") + Role(TEXT("wall"), Shell.Wall) + TEXT(";") +
			Role(TEXT("ceiling"), Shell.Ceiling);
	}
	FAcCellLightingView Lighting;
	const UAcPrefabLightService* Lights = Streamer.GetPrefabLightService();
	const bool bLit = Lights && Lights->DescribeCellLighting(Cell, Lighting);
	return FString::Printf(TEXT("%s,1,%d,%d,%d,%s,%s,%s,%d,%d,%d,%s,%d,%d,%d,%d,%d,%d,%s,%d,%s"), *Hex(Cell), bSettled && (!bLit || Lighting.bSettled),
		Shell.bShellDrawn, Shell.bReplaced, *FString::Join(Restyled, TEXT(";")), *Counted(Shell.Pieces), *Counted(Shell.Fixtures), Shell.Lights,
		Lighting.RetailLights, Lighting.RetailVisibleLights, *FString::Join(Lighting.Rooms, TEXT(";")), Lighting.Slots,
		Lighting.LitSlots, Lighting.SuppressedSlots, Lighting.BlockedSlots, Lighting.NotNeededSlots, Lighting.ReachedBy, *Surfaces, Lighting.RoomLitSlots,
		*ServerOwners(Streamer, Request));
}

/** The caller waits while this file keeps changing: it holds how many cells are done. */
static void WriteCoverageProgress(const FCoverageJob& Job)
{
	FFileHelper::SaveStringToFile(FString::Printf(TEXT("%d %d"), Job.Next - Job.Batch.Num(), Job.Requests.Num()),
		*(Job.Prefix + TEXT(".progress")));
}

static void FinishCoverage(bool bComplete)
{
	FCoverageJob& Job = *GCoverageJob;
	if (UAcWorldStreamer* Streamer = Job.Streamer.Get()) { Streamer->SetProbeEnvCells({}); }
	FTSTicker::GetCoreTicker().RemoveTicker(Job.Ticker);
	// Written aside and moved into place, so the caller never reads a partial file.
	const FString Partial = Job.Prefix + TEXT(".partial");
	if (bComplete && FFileHelper::SaveStringArrayToFile(Job.Rows, *Partial, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
		IFileManager::Get().Move(*(Job.Prefix + TEXT(".csv")), *Partial))
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("AC_DUNGEON_COVERAGE_COMPLETE cells=%d"), Job.Rows.Num() - 1);
	}
	else
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("Dungeon coverage audit stopped before it finished: cancelled, or the play session or bridge ended."));
	}
	// Last: the caller reads a missing progress file without a result as a stopped audit.
	IFileManager::Get().Delete(*(Job.Prefix + TEXT(".progress")));
	GCoverageJob.Reset();
}

static bool TickCoverage(float)
{
	if (!GCoverageJob) { return false; }
	FCoverageJob& Job = *GCoverageJob;
	UAcWorldStreamer* Streamer = Job.Streamer.Get();
	if (!Streamer)
	{
		FinishCoverage(false);
		return false;
	}
	if (Streamer->GetEnvCellSession() != Job.Session)
	{
		// The bridge was lost: every cell this audit built is gone, and the world it builds in with them.
		FinishCoverage(false);
		return false;
	}
	const double Now = FPlatformTime::Seconds();
	if (Job.Batch.IsEmpty())
	{
		if (Job.Next == Job.Requests.Num())
		{
			FinishCoverage(true);
			return false;
		}
		TSet<uint32> Probes;
		TSet<uint32> Landblocks;
		while (Job.Next < Job.Requests.Num() && Job.Batch.Num() < CoverageBatchCells)
		{
			const FCoverageRequest& Request = Job.Requests[Job.Next];
			Probes.Add(Request.Cell);
			Probes.Append(Request.Neighbours);
			Landblocks.Add(Request.Cell >> 16);
			Job.Batch.Add(Job.Next++);
		}
		Streamer->SetProbeEnvCells(Probes);
		// As a portal hold does: start the generated families' blocks, so no cell waits on its first build.
		for (const uint32 Landblock : Landblocks) { Streamer->PrefetchDungeonDressing(Landblock); }
		Job.BatchStart = Now;
		Job.LastProgress = Now;
		Job.RealizedAt.Reset();
		return true;
	}
	if (Streamer->GetEnvCellBuildCount() != Job.LastBuildCount)
	{
		Job.LastBuildCount = Streamer->GetEnvCellBuildCount();
		Job.LastProgress = Now;
	}
	bool bAllSettled = true;
	const UAcDungeonDressing* Dressing = Streamer->GetDungeonDressing();
	TMap<uint32, bool> Settled;
	for (const int32 Index : Job.Batch)
	{
		const uint32 Cell = Job.Requests[Index].Cell;
		bool bSettled = false;
		if (Streamer->IsEnvCellRealized(Cell))
		{
			// A cell built again during the batch (retired and rebuilt) starts its settle time over.
			const AActor* Shell = Streamer->FindEnvCellShellActor(Cell);
			FCoverageJob::FRealized* Realized = Job.RealizedAt.Find(Cell);
			if (!Realized || Realized->Shell.Get() != Shell)
			{
				Realized = &Job.RealizedAt.Add(Cell, {Shell, Now});
			}
			FAcCellLightingView Lighting;
			const UAcPrefabLightService* Lights = Streamer->GetPrefabLightService();
			// Not the portal hold's readiness (IsDungeonDressingReady): past its budget that answers true while the
			// block's deferred cells still draw native, which reported settled native rows (#4757).
			bSettled = Now - Realized->At >= CoverageSettleSeconds && (!Dressing || Dressing->IsLandblockSettled(Cell >> 16)) &&
				(!Lights || !Lights->DescribeCellLighting(Cell, Lighting) || Lighting.bSettled);
		}
		Settled.Add(Cell, bSettled);
		bAllSettled &= bSettled;
	}
	if (!bAllSettled && Now - Job.LastProgress < CoverageBatchTimeoutSeconds && Now - Job.BatchStart < CoverageBatchCapSeconds)
	{
		return true;
	}
	for (const int32 Index : Job.Batch)
	{
		const FCoverageRequest& Request = Job.Requests[Index];
		Job.Rows.Add(CoverageRow(*Streamer, Request, Settled.FindRef(Request.Cell)));
	}
	UE_LOG(LogAcWorldStream, Display, TEXT("Dungeon coverage: %d of %d cells"), Job.Next, Job.Requests.Num());
	Job.Batch.Reset();
	WriteCoverageProgress(Job);
	return true;
}

static void RunDungeonCoverage(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	if (Arguments.Num() == 1 && Arguments[0] == TEXT("cancel"))
	{
		if (GCoverageJob) { FinishCoverage(false); }
		Output.Log(TEXT("AC_DUNGEON_COVERAGE_CANCELLED"));
		return;
	}
	FGuid RunId;
	if (Arguments.Num() != 1 || !FGuid::ParseExact(Arguments[0], EGuidFormats::Digits, RunId))
	{
		Output.Log(TEXT("Use python -m tools.world_art.audit_dungeon_coverage during PIE (or ac.DungeonCoverage cancel)."));
		return;
	}
	if (GCoverageJob)
	{
		Output.Log(TEXT("A dungeon coverage audit is already running."));
		return;
	}
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	const FString Prefix = FPaths::ProjectSavedDir() / TEXT("DungeonCoverage") / Arguments[0];
	TArray<FString> Lines;
	if (!Streamer || !FFileHelper::LoadFileToStringArray(Lines, *(Prefix + TEXT(".cells"))))
	{
		Output.Log(TEXT("Dungeon coverage needs PIE in world and the request file."));
		return;
	}
	TUniquePtr<FCoverageJob> Job = MakeUnique<FCoverageJob>();
	Job->Prefix = Prefix;
	Job->Streamer = Streamer;
	Job->Session = Streamer->GetEnvCellSession();
	// One request per line: the cell, then its portal neighbours, in hex; then optionally "|" (joined to the last cell
	// with no space) and the server objects placed in the cell, comma-separated, each guid:setup:x:y:z (hex, hex,
	// landblock-local AC metres).
	for (const FString& Line : Lines)
	{
		FString CellsText = Line;
		FString ObjectsText;
		Line.Split(TEXT("|"), &CellsText, &ObjectsText);
		TArray<FString> Words;
		CellsText.ParseIntoArrayWS(Words);
		if (Words.IsEmpty()) { continue; }
		FCoverageRequest& Request = Job->Requests.AddDefaulted_GetRef();
		Request.Cell = static_cast<uint32>(FCString::Strtoui64(*Words[0], nullptr, 16));
		for (int32 Index = 1; Index < Words.Num(); ++Index)
		{
			Request.Neighbours.Add(static_cast<uint32>(FCString::Strtoui64(*Words[Index], nullptr, 16)));
		}
		TArray<FString> Objects;
		ObjectsText.ParseIntoArray(Objects, TEXT(","));
		for (const FString& Text : Objects)
		{
			TArray<FString> Fields;
			if (Text.ParseIntoArray(Fields, TEXT(":")) != 5) { continue; }
			FServerObject& Object = Request.Objects.AddDefaulted_GetRef();
			Object.Guid = static_cast<uint32>(FCString::Strtoui64(*Fields[0], nullptr, 16));
			Object.Setup = static_cast<uint32>(FCString::Strtoui64(*Fields[1], nullptr, 16));
			Object.Origin = FVector(FCString::Atod(*Fields[2]), FCString::Atod(*Fields[3]), FCString::Atod(*Fields[4]));
		}
	}
	Job->Rows.Add(CoverageHeader);
	GCoverageJob = MoveTemp(Job);
	GCoverageJob->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickCoverage));
	WriteCoverageProgress(*GCoverageJob);
	Output.Logf(TEXT("AC_DUNGEON_COVERAGE_STARTED cells=%d"), GCoverageJob->Requests.Num());
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonCoverage(
	TEXT("ac.DungeonCoverage"),
	TEXT("Build the requested cells where they stand and write what each draws and how it is lit (tools.world_art.audit_dungeon_coverage)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunDungeonCoverage));
#endif
