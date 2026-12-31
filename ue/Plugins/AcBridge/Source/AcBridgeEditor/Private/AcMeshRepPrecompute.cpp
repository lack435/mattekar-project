#include "AcBridgeEditorLog.h"
#include "AcMeshRepPrecomputeCommandlet.h"

#include "AcMeshRepPrecompute.h"
#include "MattekarMeshRepresentation.h"

#include "Misc/Parse.h"
#include "Misc/Paths.h"

int32 UAcMeshRepPrecomputeCommandlet::Main(const FString& Params)
{
	using namespace AcMeshRepPrecompute;
	FAcMeshRepPrecomputeOptions Options;
	// Ship decision (ADR 0041 s4, issue #1182): the shipped tier carries the props only. Whole-world
	// terrain is ~8.8 GB and never gates visibility, so terrain is walked only when asked for by
	// name (-Classes=terrain), e.g. for a size projection.
	Options.bTerrain = false;
	if (!FParse::Value(*Params, TEXT("Out="), Options.OutputDirectory) ||
		Options.OutputDirectory.IsEmpty())
	{
		Options.OutputDirectory =
			MattekarMeshRepresentation::GetMeshRepresentationShippedCacheDirectory();
	}
	FParse::Value(*Params, TEXT("Source="), Options.SourceDirectory);
	FString ClassList;
	// bShouldStopOnSeparator=false: the value is itself comma-separated.
	if (FParse::Value(*Params, TEXT("Classes="), ClassList, /*bShouldStopOnSeparator*/ false) &&
		!ClassList.IsEmpty())
	{
		Options.bTerrain = false;
		Options.bSetup = false;
		Options.bEnvCell = false;
		Options.bParticle = false;
		TArray<FString> Names;
		ClassList.ParseIntoArray(Names, TEXT(","), /*CullEmpty*/ true);
		for (FString Name : Names)
		{
			Name.TrimStartAndEndInline();
			if (Name.Equals(TEXT("terrain"), ESearchCase::IgnoreCase))
			{
				Options.bTerrain = true;
			}
			else if (Name.Equals(TEXT("setup"), ESearchCase::IgnoreCase))
			{
				Options.bSetup = true;
			}
			else if (Name.Equals(TEXT("envcell"), ESearchCase::IgnoreCase))
			{
				Options.bEnvCell = true;
			}
			else if (Name.Equals(TEXT("particle"), ESearchCase::IgnoreCase))
			{
				Options.bParticle = true;
			}
			else
			{
				UE_LOG(LogAcBridgeEditor, Error,
					TEXT("AC_MESHREP_PRECOMPUTE FAIL reason=unknown-class class=%s"), *Name);
				return 1;
			}
		}
	}
	FParse::Value(*Params, TEXT("TerrainStride="), Options.TerrainStride);
	FParse::Value(*Params, TEXT("MaxItems="), Options.MaxItemsPerClass);
	FString BlockList;
	if (FParse::Value(*Params, TEXT("TerrainBlocks="), BlockList, /*bShouldStopOnSeparator*/ false))
	{
		TArray<FString> Blocks;
		BlockList.ParseIntoArray(Blocks, TEXT(","), /*CullEmpty*/ true);
		for (const FString& Block : Blocks)
		{
			Options.TerrainBlocks.Add(FParse::HexNumber(*Block));
		}
	}
	// A smoke run or a size projection must not land in the directory the runtime reads and
	// the staging tools mirror: its files would sit beside (or stand in for) the shippable tier.
	const FString ShippedDirectory = FPaths::ConvertRelativePathToFull(
		MattekarMeshRepresentation::GetMeshRepresentationShippedCacheDirectory());
	if (!IsShippableTier(Options) &&
		FPaths::IsSamePath(FPaths::ConvertRelativePathToFull(Options.OutputDirectory), ShippedDirectory))
	{
		UE_LOG(LogAcBridgeEditor, Error,
			TEXT("AC_MESHREP_PRECOMPUTE FAIL reason=not-shippable-selection out=%s: -Classes/-MaxItems ")
			TEXT("runs need an explicit -Out outside the shipped-tier directory"), *ShippedDirectory);
		return 1;
	}

	FAcMeshRepPrecomputeReport Report;
	FString Error;
	const bool bRan = Run(Options, Report, Error);
	for (int32 Index = 0; Index < static_cast<int32>(EAcMeshRepPrecomputeClass::Count); ++Index)
	{
		const EAcMeshRepPrecomputeClass Class = static_cast<EAcMeshRepPrecomputeClass>(Index);
		const FAcMeshRepPrecomputeClassStats& Stats = Report.Get(Class);
		if (Stats.Items == 0)
		{
			continue;
		}
		UE_LOG(LogAcBridgeEditor, Display,
			TEXT("AC_MESHREP_PRECOMPUTE class=%s items=%d hits=%d generated=%d failed=%d bytes=%lld ")
			TEXT("mb=%.1f mean_kb=%.1f build_s=%.1f max_item_s=%.2f"),
			GetClassName(Class), Stats.Items, Stats.Hits, Stats.Generated, Stats.Failed,
			Stats.Bytes, Stats.Bytes / 1024.0 / 1024.0,
			Stats.Bytes / 1024.0 / FMath::Max(1, Stats.Items - Stats.Failed),
			Stats.BuildSeconds, Stats.MaxBuildSeconds);
	}
	if (Report.TerrainBlocksInWorld > 0 && Options.TerrainStride > 1)
	{
		const FAcMeshRepPrecomputeClassStats& Terrain = Report.Get(EAcMeshRepPrecomputeClass::Terrain);
		const double MeanBytes = Terrain.Bytes /
			static_cast<double>(FMath::Max(1, Terrain.Items - Terrain.Failed));
		UE_LOG(LogAcBridgeEditor, Display,
			TEXT("AC_MESHREP_PRECOMPUTE terrain_projection blocks_in_world=%d sampled=%d projected_mb=%.1f"),
			Report.TerrainBlocksInWorld, Terrain.Items,
			MeanBytes * Report.TerrainBlocksInWorld / 1024.0 / 1024.0);
	}
	const bool bPassed = bRan && Report.TotalFailed() == 0;
	const FString Total = FString::Printf(
		TEXT("out=%s total_mb=%.1f failed=%d pruned=%d pruned_mb=%.1f wall_s=%.1f%s%s"),
		*Options.OutputDirectory, Report.TotalBytes() / 1024.0 / 1024.0, Report.TotalFailed(),
		Report.PrunedFiles, Report.PrunedBytes / 1024.0 / 1024.0,
		Report.WallSeconds, Error.IsEmpty() ? TEXT("") : TEXT(" error="), *Error);
	if (bPassed)
	{
		UE_LOG(LogAcBridgeEditor, Display, TEXT("AC_MESHREP_PRECOMPUTE PASS %s"), *Total);
	}
	else
	{
		UE_LOG(LogAcBridgeEditor, Error, TEXT("AC_MESHREP_PRECOMPUTE FAIL %s"), *Total);
	}
	return bPassed ? 0 : 1;
}
