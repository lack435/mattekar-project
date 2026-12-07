// ac.DungeonFeatureSurvey: extract the features (AcDungeonFeatures) of every distinct dungeon shape in the Local
// export, once each as a session would, and time it (#4449 phase 2). Writes one CSV row per shape for review,
// with the cells that use it, so the most-used shapes come first.
#if WITH_EDITOR
#include "AcBridgeSubsystem.h"
#include "AcDungeonFeatures.h"
#include "AcWorldStreamer.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"

namespace
{
	struct FSurveyedShape
	{
		AcDungeonFeatures::FShapeFeatures Features;
		uint32 FirstCell = 0;
		int32 Cells = 0;
		double Seconds = 0.0;
	};
}

static const TCHAR* CeilingName(AcDungeonFeatures::ECeiling Ceiling)
{
	switch (Ceiling)
	{
	case AcDungeonFeatures::ECeiling::Open: return TEXT("open");
	case AcDungeonFeatures::ECeiling::Flat: return TEXT("flat");
	case AcDungeonFeatures::ECeiling::Stepped: return TEXT("stepped");
	case AcDungeonFeatures::ECeiling::Vaulted: return TEXT("vaulted");
	default: return TEXT("none");
	}
}

static int32 CountEnds(const TArray<AcDungeonFeatures::FWallRun>& Runs, AcDungeonFeatures::EEnd Kind)
{
	int32 Count = 0;
	for (const AcDungeonFeatures::FWallRun& Run : Runs)
	{
		Count += (Run.StartEnd.Kind == Kind ? 1 : 0) + (Run.EndEnd.Kind == Kind ? 1 : 0);
	}
	return Count;
}

static void RunDungeonFeatureSurvey(const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
{
	using namespace AcDungeonFeatures;
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcWorldStreamer* Streamer = Bridge ? Bridge->GetDomain<UAcWorldStreamer>() : nullptr;
	if (!Streamer)
	{
		Output.Log(TEXT("Dungeon feature survey needs PIE with the Local export."));
		return;
	}
	TMap<FSHAHash, FSurveyedShape> Shapes;
	int32 Blocks = 0;
	int32 Cells = 0;
	const double Start = FPlatformTime::Seconds();
	const bool bRead = Streamer->VisitAllEnvCellBlocks([&](uint32 Word, const TMap<uint32, FAcEnvCell>& BlockCells)
	{
		++Blocks;
		for (const TPair<uint32, FAcEnvCell>& Pair : BlockCells)
		{
			++Cells;
			const FSHAHash Key = AcDungeonFeatures::Key(Pair.Value);
			if (FSurveyedShape* Known = Shapes.Find(Key))
			{
				++Known->Cells;
				continue;
			}
			FSurveyedShape& Shape = Shapes.Add(Key);
			Shape.FirstCell = Pair.Key;
			Shape.Cells = 1;
			const double Begin = FPlatformTime::Seconds();
			Shape.Features = Extract(Pair.Value);
			Shape.Seconds = FPlatformTime::Seconds() - Begin;
		}
	});
	const double Total = FPlatformTime::Seconds() - Start;
	if (!bRead)
	{
		Output.Log(TEXT("Dungeon feature survey: the EnvCells are not bin-backed."));
		return;
	}
	TArray<FSurveyedShape*> Ordered;
	for (TPair<FSHAHash, FSurveyedShape>& Pair : Shapes) { Ordered.Add(&Pair.Value); }
	Ordered.Sort([](const FSurveyedShape& A, const FSurveyedShape& B) { return A.Cells != B.Cells ? A.Cells > B.Cells : A.FirstCell < B.FirstCell; });
	TArray<FString> Rows{TEXT("shape,first_cell,cells,geometry,slots,floors,floor_area,bases,base_length,inside,outside,jambs,free,tops,")
		TEXT("tops_under_ceiling,side_openings,unresolved,up,down,ceiling,ceiling_low,ceiling_high,microseconds,unresolved_boxes")};
	TArray<double> Costs;
	double Extracting = 0.0;
	int32 Geometry = 0;
	int32 Bases = 0;
	int32 Corners = 0;
	int32 Openings = 0;
	int32 Unresolved = 0;
	TMap<FString, int32> Ceilings;
	for (const FSurveyedShape* Shape : Ordered)
	{
		const FShapeFeatures& Features = Shape->Features;
		Extracting += Shape->Seconds;
		Costs.Add(Shape->Seconds);
		Geometry += Features.bHasGeometry ? 1 : 0;
		double Area = 0.0;
		for (const FFloorRegion& Region : Features.Floors) { Area += Region.Area; }
		double Length = 0.0;
		for (const FWallRun& Run : Features.Bases) { Length += Run.Length(); }
		int32 Side = 0, Loose = 0, Up = 0, Down = 0;
		TArray<FString> LooseBoxes;
		for (const FOpening& Opening : Features.Openings)
		{
			Side += Opening.Kind == EOpening::Side ? 1 : 0;
			Loose += Opening.Kind == EOpening::Side && !Opening.bResolved ? 1 : 0;
			if (Opening.Kind == EOpening::Side && !Opening.bResolved)
			{
				LooseBoxes.Add(FString::Printf(TEXT("%.2f %.2f %.2f / %.2f %.2f %.2f"), Opening.Min.X, Opening.Min.Y, Opening.Min.Z, Opening.Max.X, Opening.Max.Y, Opening.Max.Z));
			}
			Up += Opening.Kind == EOpening::Up ? 1 : 0;
			Down += Opening.Kind == EOpening::Down ? 1 : 0;
		}
		int32 UnderCeiling = 0;
		for (const FWallRun& Top : Features.Tops) { UnderCeiling += Top.bUnderCeiling ? 1 : 0; }
		Bases += Features.Bases.Num();
		Corners += Features.Corners.Num();
		Openings += Features.Openings.Num();
		Unresolved += Loose;
		if (Features.bHasGeometry) { ++Ceilings.FindOrAdd(CeilingName(Features.Ceiling)); }
		Rows.Add(FString::Printf(TEXT("%08X,%08X,%d,%d,%d,%d,%.3f,%d,%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s,%.3f,%.3f,%.1f,%s"),
			Features.ShapeKey, Shape->FirstCell, Shape->Cells, Features.bHasGeometry ? 1 : 0, Features.Slots.Num(), Features.Floors.Num(),
			Area, Features.Bases.Num(), Length, CountEnds(Features.Bases, EEnd::InsideCorner), CountEnds(Features.Bases, EEnd::OutsideCorner),
			CountEnds(Features.Bases, EEnd::Jamb), CountEnds(Features.Bases, EEnd::Free), Features.Tops.Num(), UnderCeiling, Side, Loose, Up, Down,
			CeilingName(Features.Ceiling), Features.CeilingLow, Features.CeilingHigh, Shape->Seconds * 1e6, *FString::Join(LooseBoxes, TEXT("|"))));
	}
	const FString Csv = FPaths::ProjectSavedDir() / TEXT("DungeonFeatures") / (FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S")) + TEXT(".csv"));
	if (!FFileHelper::SaveStringArrayToFile(Rows, *Csv, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Output.Logf(TEXT("Dungeon feature survey: could not write %s."), *Csv);
		return;
	}
	Costs.Sort();
	const double Median = Costs.IsEmpty() ? 0.0 : Costs[Costs.Num() / 2];
	const double Slowest = Costs.IsEmpty() ? 0.0 : Costs.Last();
	TArray<FString> CeilingCounts;
	for (const TPair<FString, int32>& Pair : Ceilings) { CeilingCounts.Add(FString::Printf(TEXT("%s:%d"), *Pair.Key, Pair.Value)); }
	CeilingCounts.Sort();
	Output.Logf(TEXT("AC_DUNGEON_FEATURES blocks=%d cells=%d shapes=%d with_geometry=%d extract_seconds=%.3f median_us=%.1f slowest_us=%.1f ")
		TEXT("read_seconds=%.3f bases=%d corners=%d openings=%d unresolved=%d ceilings=%s csv=%s"), Blocks, Cells, Shapes.Num(), Geometry,
		Extracting, Median * 1e6, Slowest * 1e6, Total - Extracting, Bases, Corners, Openings, Unresolved, *FString::Join(CeilingCounts, TEXT("|")), *Csv);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GDungeonFeatureSurvey(
	TEXT("ac.DungeonFeatureSurvey"),
	TEXT("Extract the features of every distinct dungeon shape in the Local export, timed, with a per-shape CSV (#4449)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(&RunDungeonFeatureSurvey));
#endif
