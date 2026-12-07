// Snow foot-contact trail history: journaling, capacity maintenance, and replay of durable
// tracks into the Ultra snow window. UAcSurfaceResponseDomain is declared once in the public
// header and implemented across several translation units. Pure code motion split out of
// AcSurfaceResponseSnow.cpp -- behavior is unchanged.

#include "AcSurfaceResponseDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "DrawDebugHelpers.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "ProfilingDebugging/CsvProfiler.h"

#include "AcSurfaceResponseInternal.h"

namespace
{
	constexpr int32 MaxTrailSegments = 8192;
	constexpr int32 MaxTrailSegmentsPerLandblock = 256;
	constexpr int32 MaxActiveTrailSegments = 7680;
	constexpr int32 MaxActiveTrailSegmentsPerLandblock = 240;
	// Match the accumulation material's Compaction -= Dt / 45 decay. Replay history must not
	// resurrect a trail after its live compaction channel has visibly reached zero.
	constexpr double TrailMaximumLifeSeconds = 45.0;
	constexpr double TrailFadeSeconds = 45.0;
	constexpr float TrailCoalesceGapCm = 60.0f;
	constexpr float TrailCoalesceMaxLengthCm = 300.0f;
}

void UAcSurfaceResponseDomain::JournalTrailSegment(uint64 SourceKey, const FVector2D& StartCm,
	const FVector2D& EndCm, float RadiusCm)
{
	const float BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const int32 BlockX = FMath::Clamp(FMath::FloorToInt(EndCm.X / BlockCm), 0, 255);
	const int32 BlockY = FMath::Clamp(FMath::FloorToInt(-EndCm.Y / BlockCm), 0, 255);
	const uint32 Word = (static_cast<uint32>(BlockX) << 8) | static_cast<uint32>(BlockY);
	for (int32 Index = TrailHistory.Num() - 1; Index >= 0; --Index)
	{
		FAcSnowTrailSegment& Existing = TrailHistory[Index];
		if (Existing.SourceKey != SourceKey || Existing.LandblockWord != Word ||
			Existing.PressureFadeIntegral >= 0.0)
		{
			continue;
		}
		if (FVector2D::Distance(Existing.EndCm, StartCm) <= TrailCoalesceGapCm &&
			FVector2D::Distance(Existing.StartCm, EndCm) <= TrailCoalesceMaxLengthCm)
		{
			Existing.EndCm = EndCm;
			Existing.RadiusCm = FMath::Max(Existing.RadiusCm, RadiusCm);
			return;
		}
		break;
	}

	int32 BlockCount = 0;
	int32 ActiveGlobal = 0;
	int32 ActiveBlock = 0;
	for (const FAcSnowTrailSegment& Segment : TrailHistory)
	{
		BlockCount += Segment.LandblockWord == Word ? 1 : 0;
		if (Segment.PressureFadeIntegral < 0.0)
		{
			++ActiveGlobal;
			ActiveBlock += Segment.LandblockWord == Word ? 1 : 0;
		}
	}
	const AcSurfaceMath::TrailAdmission Admission = AcSurfaceMath::ResolveTrailAdmission(
		ActiveGlobal, TrailHistory.Num(), ActiveBlock, BlockCount,
		MaxActiveTrailSegments, MaxTrailSegments,
		MaxActiveTrailSegmentsPerLandblock, MaxTrailSegmentsPerLandblock);
	if (Admission.bFadeOldest)
	{
		int32 OldestIndex = INDEX_NONE;
		double OldestBorn = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < TrailHistory.Num(); ++Index)
		{
			const FAcSnowTrailSegment& Segment = TrailHistory[Index];
			const bool bEligible = ActiveGlobal >= MaxActiveTrailSegments ||
				Segment.LandblockWord == Word;
			if (bEligible && Segment.PressureFadeIntegral < 0.0 && Segment.BornIntegral < OldestBorn)
			{
				OldestBorn = Segment.BornIntegral;
				OldestIndex = Index;
			}
		}
		if (OldestIndex != INDEX_NONE)
		{
			TrailHistory[OldestIndex].PressureFadeIntegral = TerrainSnowTotalIntegral;
		}
	}
	if (Admission.bEvictOldestFading)
	{
		int32 OldestIndex = INDEX_NONE;
		double OldestBorn = TNumericLimits<double>::Max();
		for (int32 Index = 0; Index < TrailHistory.Num(); ++Index)
		{
			const FAcSnowTrailSegment& Segment = TrailHistory[Index];
			const bool bEligible = TrailHistory.Num() >= MaxTrailSegments ||
				Segment.LandblockWord == Word;
			if (bEligible && Segment.PressureFadeIntegral >= 0.0 && Segment.BornIntegral < OldestBorn)
			{
				OldestBorn = Segment.BornIntegral;
				OldestIndex = Index;
			}
		}
		if (OldestIndex != INDEX_NONE) { TrailHistory.RemoveAt(OldestIndex); }
	}
	if (Admission.bFadeOldest || Admission.bEvictOldestFading)
	{
		++TrailCapacityPressureCount;
		if (TrailCapacityPressureCount == 1 || FMath::IsPowerOfTwo(TrailCapacityPressureCount))
		{
			UE_LOG(LogAcWeather, Warning,
				TEXT("AC surface snow: trail capacity pressure %u (global=%d, block 0x%04X=%d); oldest faded/evicted, new admitted"),
				TrailCapacityPressureCount, TrailHistory.Num(), Word, BlockCount);
		}
	}

	FAcSnowTrailSegment Segment;
	Segment.LandblockWord = Word;
	Segment.SourceKey = SourceKey;
	Segment.StartCm = StartCm;
	Segment.EndCm = EndCm;
	Segment.RadiusCm = FMath::Max(RadiusCm, 1.0f);
	Segment.BornIntegral = TerrainSnowTotalIntegral;
	TrailHistory.Add(Segment);
}

void UAcSurfaceResponseDomain::MaintainTrailHistory()
{
	if (TerrainSnowTotalIntegral - LastTrailMaintenanceIntegral < 1.0) { return; }
	LastTrailMaintenanceIntegral = TerrainSnowTotalIntegral;
	for (auto It = TrailHistory.CreateIterator(); It; ++It)
	{
		const double NaturalAge = TerrainSnowTotalIntegral - It->BornIntegral;
		const double PressureAge = It->PressureFadeIntegral >= 0.0
			? TerrainSnowTotalIntegral - It->PressureFadeIntegral : 0.0;
		if (NaturalAge >= TrailMaximumLifeSeconds ||
			(It->PressureFadeIntegral >= 0.0 && PressureAge >= TrailFadeSeconds))
		{
			It.RemoveCurrent();
		}
	}
}

void UAcSurfaceResponseDomain::ReplayTrailHistory(UWorld* World)
{
	if (!World || !bSnowUltra || !bHaveSnowAnchor || TrailHistory.IsEmpty()) { return; }
	const float SpanM = AcSurfaceResponsePrivate::SnowWindowBlocks * AcUtil::AcLandblockMeters;
	TArray<FLinearColor> Batch;
	Batch.Reserve(AcSurfaceResponsePrivate::MaxTrackSamples);
	int32 Replayed = 0;
	auto Flush = [&]()
	{
		if (Batch.IsEmpty()) { return; }
		// A tiny positive step enables the track stamp without materially advancing snowfall/melt.
		AdvanceSnow(World, 0.0f, 0.0001f, FVector2D::ZeroVector, Batch);
		Batch.Reset();
	};
	for (const FAcSnowTrailSegment& Segment : TrailHistory)
	{
		const float Strength = AcSurfaceMath::TrailStrength(TerrainSnowTotalIntegral,
			Segment.BornIntegral, Segment.PressureFadeIntegral,
			TrailMaximumLifeSeconds, TrailFadeSeconds);
		if (Strength <= 0.0f) { continue; }
		auto ToUv = [&](const FVector2D& PositionCm)
		{
			const float WorldX = PositionCm.X / AcUtil::AcToUe;
			const float WorldY = -PositionCm.Y / AcUtil::AcToUe;
			return FVector2D(
				WorldX / SpanM - static_cast<float>(SnowMinBlockX) / AcSurfaceResponsePrivate::SnowWindowBlocks,
				WorldY / SpanM - static_cast<float>(SnowMinBlockY) / AcSurfaceResponsePrivate::SnowWindowBlocks);
		};
		const FVector2D StartUv = ToUv(Segment.StartCm);
		const FVector2D EndUv = ToUv(Segment.EndCm);
		const float MinU = FMath::Min(StartUv.X, EndUv.X);
		const float MaxU = FMath::Max(StartUv.X, EndUv.X);
		const float MinV = FMath::Min(StartUv.Y, EndUv.Y);
		const float MaxV = FMath::Max(StartUv.Y, EndUv.Y);
		if (MaxU < 0.0f || MinU > 1.0f || MaxV < 0.0f || MinV > 1.0f) { continue; }
		if (Batch.Num() + 2 > AcSurfaceResponsePrivate::MaxTrackSamples) { Flush(); }
		const float RadiusUv = (Segment.RadiusCm / AcUtil::AcToUe) / SpanM;
		// Negative W starts an independent segment; abs(W) is its replay strength. Live tracks
		// retain W=0, which the material interprets as full strength and continuous ordering.
		Batch.Emplace(StartUv.X, StartUv.Y, RadiusUv, -Strength);
		Batch.Emplace(EndUv.X, EndUv.Y, RadiusUv, Strength);
		++Replayed;
	}
	Flush();
	if (Replayed > 0)
	{
		UE_LOG(LogAcWeather, Log, TEXT("AC surface snow: replayed %d trail segments into 0x%04X window"),
			Replayed, SnowAnchorWord);
	}
}
