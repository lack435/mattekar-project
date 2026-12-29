// ============================================================================
// Water-terrain ownership: ADR 0031 exact TerrainClassic inverse and the terrain-side
// binding, plane and staging work. The ownership resources, revision, lifecycle sink and
// rendition participant live in UAcWaterOwnershipService (AcWaterOwnershipService.cpp).
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWaterBuild.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerWaterFlow.h"
#include "AcGroundWindow.h"
#include "AcWaterOwnershipService.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEffectsDomain.h"
#include "AcPresentationFrameDomain.h"
#include "AcFrameContext.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"

#include "AcBridgeLog.h"


bool FAcWaterTerrainOwnershipBindingV1::IsPreparedTerrainClassic() const
{
	const int64 SampleCount = static_cast<int64>(GridSide) * GridSide;
	if (OwnerBit != 0)
	{
		return false;
	}
	for (uint8 NeighborOwnerBit : NeighborOwnerBits)
	{
		if (NeighborOwnerBit != 0)
		{
			return false;
		}
	}
	return !AcwmArtifactIdentity.IsZero() && !BodyId.IsZero() && !RegionId.IsZero() &&
		CandidateGeneration != 0 && StreamGeneration != 0 && OwnerEpoch != 0 &&
		GridSide != 0 && SampleCount <= MAX_int32 &&
		Coverage.Num() == SampleCount && Validity.Num() == SampleCount &&
		RouteBoundary.Num() == SampleCount;
}

void UAcWorldStreamer::SetWaterLifecycleSink(
	TFunction<bool(const FAcWaterLandblockLifecycleEventV1&)> InSink)
{
	WaterOwnership->SetLifecycleSink(MoveTemp(InSink));
}

void UAcWorldStreamer::ClearWaterLifecycleSink()
{
	WaterOwnership->ClearLifecycleSink();
}

bool UAcWorldStreamer::PublishWaterLifecycle(
	EAcWaterLandblockLifecycleV1 Kind, uint32 Landblock, uint64 StreamGeneration)
{
	return WaterOwnership->PublishLifecycle(Kind, Landblock, StreamGeneration);
}

uint64 UAcWorldStreamer::GetWaterOwnershipRevision() const
{
	return WaterOwnership->GetRevision();
}

int32 UAcWorldStreamer::GetWaterOwnershipResourceCount() const
{
	return WaterOwnership->GetResourceCount();
}

bool UAcWorldStreamer::BuildWaterOwnershipBinding(
	const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
	uint64 CandidateGeneration, uint64 StreamGeneration, uint64 OwnerEpoch,
	FAcWaterTerrainOwnershipBindingV1& OutBinding, FString& OutError)
{
	OutBinding = {};
	OutError.Reset();
	if (CandidateGeneration == 0 || StreamGeneration == 0 || OwnerEpoch == 0)
	{
		OutError = TEXT("water ownership binding requires nonzero candidate, stream, and owner epochs");
		return false;
	}
	const FAcWaterMaskRegionV1* MaskRegion =
		Artifacts.GetMask().FindRegionByLandblock(BoundLandblock);
	if (MaskRegion == nullptr)
	{
		OutError = TEXT("water ownership binding has no ACWM region for the runtime landblock");
		return false;
	}
	const FAcWaterOwnershipRegionV1* Ownership =
		Artifacts.GetIndexAndTiles().FindOwnershipRegion(MaskRegion->RegionId);
	if (Ownership == nullptr || !(Ownership->BodyId == MaskRegion->BodyId) ||
		Ownership->SourceLandblock != MaskRegion->SourceLandblock ||
		MaskRegion->BoundLandblock != BoundLandblock)
	{
		OutError = TEXT("water ownership binding disagrees with the validated ACWB/ACWM region closure");
		return false;
	}
	const int64 SampleCount = static_cast<int64>(MaskRegion->GridSide) * MaskRegion->GridSide;
	if (MaskRegion->GridSide == 0 || SampleCount > MAX_int32 ||
		MaskRegion->Coverage.Num() != SampleCount || MaskRegion->Validity.Num() != SampleCount ||
		MaskRegion->RouteBoundary.Num() != SampleCount)
	{
		OutError = TEXT("water ownership binding has an incomplete ACWM sample plane");
		return false;
	}
	bool bHasManagedWater = false;
	for (int32 Index = 0; Index < SampleCount; ++Index)
	{
		if (MaskRegion->Validity[Index] == 0 && MaskRegion->Coverage[Index] != 0)
		{
			OutError = TEXT("water ownership binding exposes coverage outside ACWM validity");
			return false;
		}
		bHasManagedWater |= MaskRegion->Validity[Index] != 0 && MaskRegion->Coverage[Index] != 0;
	}
	if (!bHasManagedWater)
	{
		OutError = TEXT("water ownership binding region contains no managed source-water samples");
		return false;
	}

	OutBinding.AcwmArtifactIdentity = Artifacts.GetMask().GetArtifactIdentity();
	OutBinding.BodyId = MaskRegion->BodyId;
	OutBinding.WakeOwner = Ownership->BodyIndex + 2;
	OutBinding.RegionId = MaskRegion->RegionId;
	OutBinding.CandidateGeneration = CandidateGeneration;
	OutBinding.StreamGeneration = StreamGeneration;
	OutBinding.OwnerEpoch = OwnerEpoch;
	OutBinding.SourceLandblock = MaskRegion->SourceLandblock;
	OutBinding.BoundLandblock = BoundLandblock;
	OutBinding.GridSide = MaskRegion->GridSide;
	OutBinding.MinimumXcm = MaskRegion->MinimumXcm;
	OutBinding.MinimumYcm = MaskRegion->MinimumYcm;
	OutBinding.MaximumXcm = MaskRegion->MaximumXcm;
	OutBinding.MaximumYcm = MaskRegion->MaximumYcm;
	OutBinding.Coverage = MaskRegion->Coverage;
	OutBinding.Validity = MaskRegion->Validity;
	OutBinding.RouteBoundary = MaskRegion->RouteBoundary;
	OutBinding.ShoreBand = MaskRegion->ShoreBand;
	OutBinding.OwnerBit = 0;
	for (uint8& NeighborOwnerBit : OutBinding.NeighborOwnerBits)
	{
		NeighborOwnerBit = 0;
	}
	return OutBinding.IsPreparedTerrainClassic();
}

uint64 UAcWorldStreamer::AllocateWaterOwnerEpoch()
{
	return WaterOwnership->AllocateOwnerEpoch();
}

bool UAcWorldStreamer::PrepareWaterOwnershipBinding(
	const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
	uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
	FString& OutError)
{
	check(IsInGameThread());
	const TWeakObjectPtr<AActor>* Terrain = State().TerrainActors.Find(BoundLandblock);
	const uint64 StreamGeneration = State().TerrainStreamGenerations.FindRef(BoundLandblock);
	if (Terrain == nullptr || !Terrain->IsValid() || StreamGeneration == 0 ||
		!IsLandblockRealized(BoundLandblock, false, 0))
	{
		OutBinding = {};
		OutError = TEXT("water ownership binding requires a completely realized exterior landblock");
		return false;
	}
	return BuildWaterOwnershipBinding(
		Artifacts, BoundLandblock, CandidateGeneration, StreamGeneration,
		AllocateWaterOwnerEpoch(), OutBinding, OutError);
}

bool UAcWorldStreamer::IsWaterOwnershipBindingCurrent(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration) const
{
	const TWeakObjectPtr<AActor>* Terrain = State().TerrainActors.Find(Binding.BoundLandblock);
	return Binding.IsPreparedTerrainClassic() && Terrain != nullptr && Terrain->IsValid() &&
		IsLandblockRealized(Binding.BoundLandblock, false, 0) &&
		State().TerrainStreamGenerations.FindRef(Binding.BoundLandblock) == Binding.StreamGeneration &&
		CandidateGeneration == Binding.CandidateGeneration &&
		Artifacts.GetMask().GetArtifactIdentity() == Binding.AcwmArtifactIdentity;
}

bool UAcWorldStreamer::HasWaterOwnershipResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	return WaterOwnership->HasResources(Binding);
}

void UAcWorldStreamer::RemoveWaterOwnershipResources(uint32 BoundLandblock)
{
	WaterOwnership->RemoveResources(BoundLandblock);
}

bool AcWaterBuild::BuildResourcePlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
	TArray<uint8>& OutShoreBand, FString& OutError)
{
	OutCoverageValidity.Reset();
	OutRouteBoundary.Reset();
	OutShoreBand.Reset();
	OutError.Reset();
	const int32 SampleCount = Binding.Coverage.Num();
	if (!Binding.IsPreparedTerrainClassic() || Binding.GridSide > 128 || SampleCount <= 0 ||
		Binding.Validity.Num() != SampleCount || Binding.RouteBoundary.Num() != SampleCount ||
		Binding.ShoreBand.Num() != SampleCount ||
		static_cast<int64>(Binding.GridSide) * Binding.GridSide != SampleCount)
	{
		OutError = TEXT("water ownership resource planes are incomplete");
		return false;
	}
	OutCoverageValidity.SetNumUninitialized(SampleCount * 2);
	for (int32 Index = 0; Index < SampleCount; ++Index)
	{
		OutCoverageValidity[Index * 2] = Binding.Coverage[Index];
		// ACWM validity is a boolean 0/1 byte (the parser rejects anything else), but this
		// plane becomes the G channel of a UNORM PF_R8G8 texture the shaders read in [0,1]:
		// M_AcWaterSurface multiplies coverage.R * validity.G into its opacity mask (and its
		// wave land gate is step(0.5, G)), and M_AcTerrainSplat's ADR 0031 owner cut removes
		// coverage.R * validity.G of the terrain water fraction. A raw 1 byte reads as 1/255,
		// which dither-discards the dedicated surface and leaves the terrain cut a no-op, so
		// saturate the boolean to 255 here at the texture seam.
		OutCoverageValidity[Index * 2 + 1] = Binding.Validity[Index] != 0 ? 255 : 0;
	}
	OutRouteBoundary = Binding.RouteBoundary;
	OutShoreBand = Binding.ShoreBand;
	return true;
}

static bool BuildWaterMarshAndFlowPlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding, int32 PaddedSide,
	int32 Dim, float CellCm,
	TFunctionRef<const FAcLandblockTerrain*(uint32)> LookupTerrain,
	TArray<uint8>& OutMarshPlane, TArray<uint8>& OutFlowPlane);

bool UAcWorldStreamer::InstallWaterOwnershipPlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	const AcWaterBuild::FPlanes& Planes,
	const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration,
	FString& OutError)
{
	check(IsInGameThread());
	OutError.Reset();
	if (!IsWaterOwnershipBindingCurrent(Binding, Artifacts, CandidateGeneration))
	{
		OutError = TEXT("water ownership resources require a current realized terrain binding");
		return false;
	}
	if (HasWaterOwnershipResources(Binding))
	{
		return true;
	}
	constexpr int32 MaximumWaterOwnershipResourceLandblocks = AcGroundWindow::MaxLandblocks;
	if (!WaterOwnership->HasLandblockState(Binding.BoundLandblock) &&
		WaterOwnership->GetResourceCount() >= MaximumWaterOwnershipResourceLandblocks)
	{
		OutError = TEXT("water ownership resource landblock bound exceeded");
		return false;
	}
	UTexture2D* CoverageTexture = AcWorldStreamerPrivate::MakeControlTexture(
		Planes.Side, Planes.Coverage.GetData(), 4, false);
	UTexture2D* BoundaryTexture = AcWorldStreamerPrivate::MakeControlTexture(
		Planes.Side, Planes.Boundary.GetData(), 4, false);
	UTexture2D* ShoreTexture = AcWorldStreamerPrivate::MakeControlTexture(
		Planes.Side, Planes.Shore.GetData(), 4, false);
	if (CoverageTexture == nullptr || BoundaryTexture == nullptr || ShoreTexture == nullptr)
	{
		OutError = TEXT("water ownership resource texture allocation failed");
		return false;
	}
	return WaterOwnership->InstallResources(Binding, *CoverageTexture, *BoundaryTexture,
		*ShoreTexture, OutError);
}

static void CollectWaterShorelineTexels(const AcWaterBuild::FTerrain& Terrain,
	const FAcWaterTerrainOwnershipBindingV1& Binding, TArray<FVector2f>& OutTexels);

bool AcWaterBuild::BuildPlanes(const FTerrain& Terrain, const FAcWaterTerrainOwnershipBindingV1& Binding,
	const FAcWaterArtifactGroup& Artifacts, FPlanes& OutPlanes, FString& OutError)
{
	OutPlanes = {};
	const float CellCm = Terrain.CellSizeM * 100.0f;
	TArray<uint8> CoverageValidity;
	TArray<uint8> RouteBoundary;
	TArray<uint8> ShoreBand;
	TArray<uint8> TypeWeight;
	if (!BuildPaddedPlanes(
			Terrain.View(), Binding, Artifacts, CoverageValidity, RouteBoundary, ShoreBand, TypeWeight, OutError))
	{
		return false;
	}
	// All three planes feed CONTINUOUS shader responses (the coverage fade, the route-boundary
	// roughness lerp, and the shore-distance wave fade), so they sample bilinear: nearest turned
	// every mask texel (~150 cm at grid 128) into a hard square, which is what made the shoreline
	// read as blocky steps. Issue #1102: the planes are padded with a neighbour gutter
	// (WaterOwnershipGutter texels a side, one mesh cell + 1 since #1118) and BOTH consumers map
	// the block through ComputeWaterOwnershipUv, so bilinear and blurred reads agree across
	// landblock joints instead of each tile clamping to its own edge texel.
	const int32 PaddedSide = static_cast<int32>(Binding.GridSide) +
		2 * AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	// Issue #7686: per-texel 3x3-continuous marsh/mud tint (0 = clear water, 255 = full swamp)
	// and running-water flow mask (0 = standing/sea, 255 = 0x10/0x16 river current). Packed into
	// WaterCoverageValidity.B/A (shared by M_AcTerrainSplat and M_AcWaterSurface with zero extra
	// SRV slots).
	TArray<uint8> MarshTint;
	TArray<uint8> FlowMask;
	const auto LookupTerrain = [&Terrain](uint32 Lb) -> const FAcLandblockTerrain*
	{
		return Terrain.FindRendered(Lb);
	};
	if (!BuildWaterMarshAndFlowPlanes(Binding, PaddedSide, Terrain.VertexDim, CellCm,
		LookupTerrain, MarshTint, FlowMask))
	{
		MarshTint.Init(0, static_cast<int64>(PaddedSide) * PaddedSide);
		FlowMask.Init(0, static_cast<int64>(PaddedSide) * PaddedSide);
	}
	TArray<uint8>& CoverageRgba = OutPlanes.Coverage;
	CoverageRgba.SetNumUninitialized(static_cast<int64>(PaddedSide) * PaddedSide * 4);
	for (int32 Index = 0; Index < PaddedSide * PaddedSide; ++Index)
	{
		CoverageRgba[Index * 4] = CoverageValidity[Index * 2];
		CoverageRgba[Index * 4 + 1] = CoverageValidity[Index * 2 + 1];
		CoverageRgba[Index * 4 + 2] = MarshTint.IsValidIndex(Index) ? MarshTint[Index] : 0;
		CoverageRgba[Index * 4 + 3] = FlowMask.IsValidIndex(Index) ? FlowMask[Index] : 0;
	}
	// Issue #7727: pack global directional river flowmap into WaterRouteBoundary.G/B/A alongside
	// the existing RouteBoundary seam mask in R (both M_AcWaterSurface and M_AcTerrainSplat share
	// WaterRouteBoundary via ComputeWaterOwnershipUv with zero extra texture bindings/samplers).
	TArray<uint8> FlowDirX;
	TArray<uint8> FlowDirY;
	TArray<uint8> FlowSpeed;
	AcWorldStreamerWaterFlow::SampleFlowPlanes(
		Binding, PaddedSide, Terrain.VertexDim, CellCm,
		AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide), Terrain.RiverFlow,
		FlowDirX, FlowDirY, FlowSpeed);
	TArray<uint8>& BoundaryRgba = OutPlanes.Boundary;
	BoundaryRgba.SetNumUninitialized(static_cast<int64>(PaddedSide) * PaddedSide * 4);
	for (int32 Index = 0; Index < PaddedSide * PaddedSide; ++Index)
	{
		BoundaryRgba[Index * 4] = RouteBoundary[Index];
		BoundaryRgba[Index * 4 + 1] = FlowDirX[Index];
		BoundaryRgba[Index * 4 + 2] = FlowDirY[Index];
		BoundaryRgba[Index * 4 + 3] = FlowSpeed[Index];
	}
	// A missing terrain record has no known shore. Use the same offshore G = 0
	// as a tile without shoreline samples. The ACWM shore band in R still
	// attenuates the waves at the edge of the recorded water body.
	TArray<FVector2f> ShorelineTexels;
	CollectWaterShorelineTexels(Terrain, Binding, ShorelineTexels);
	TArray<uint8> LandProximity;
	AcWaterTerrainGrid::BuildWaterLandProximityPlane(PaddedSide, ShorelineTexels, LandProximity);
	// Issue #1164 / #7686 / #7768: the shore texture is RGBA8 -- R the shore band, G the shore
	// proximity, B the per-texel wave/foam TYPE WEIGHT (sampled from the live terrain record on
	// ACWM and terrain-derived landblocks alike so 0x10 inland rivers connected to the ocean stay
	// fresh water instead of inheriting ocean surf, while 0x12..0x14 sea receives swell according to exposure
	// defaults to 255 when no terrain record exists), A the #7768 impassable all-water landblock
	// drop-off signed distance ramp (0 = passable, 128 = exact bWholeBlockWet boundary, 255 = abyss).
	if (!Binding.bTerrainDerived && Terrain.FindRendered(Binding.BoundLandblock) != nullptr)
	{
		const int32 N = static_cast<int32>(FMath::Max<uint32>(1u, Binding.GridSide));
		const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
		const double Width = FMath::Max(1.0, static_cast<double>(Binding.MaximumXcm - Binding.MinimumXcm));
		const double Height = FMath::Max(1.0, static_cast<double>(Binding.MaximumYcm - Binding.MinimumYcm));
		const double TexelXcm = Width / N;
		const double TexelYcm = Height / N;
		TypeWeight.SetNumUninitialized(static_cast<int64>(PaddedSide) * PaddedSide);
		const TArray<bool> RuntimeSea = BuildRuntimeSeaTexels(Terrain.View(), Binding);
		for (int32 Row = 0; Row < PaddedSide; ++Row)
		{
			const double Ycm = static_cast<double>(Binding.MinimumYcm) + (Row - G + 0.5) * TexelYcm;
			for (int32 Col = 0; Col < PaddedSide; ++Col)
			{
				const double Xcm = static_cast<double>(Binding.MinimumXcm) + (Col - G + 0.5) * TexelXcm;
				float LandW = 1.0f;
				float TypeW = 0.0f;
				// The sea's cells keep the dilated weight, or their dry texels would freeze a frost ribbon (#8445).
				if (RuntimeSea[Row * PaddedSide + Col]) { continue; }
				SampleTerrainDerivedWater(Terrain.View(), Xcm, Ycm, LandW, TypeW);
				// Dry ACWM texels carry the fresh default so a river bank cannot seed surf.
				const uint8 Quantized = (LandW < 0.999f)
					? static_cast<uint8>(FMath::RoundToInt(255.0f * FMath::Clamp(TypeW, 0.0f, 1.0f)))
					: static_cast<uint8>(77); // 0.30 fresh default on land edge of ACWM 0x10 bodies
				TypeWeight[static_cast<int64>(Row) * PaddedSide + Col] = Quantized;
			}
		}
	}
	TArray<uint8> ImpassableDropOff;
	AcWorldStreamerWaterFlow::SampleImpassableWaterDropOffPlane(
		Binding, PaddedSide, Terrain.VertexDim, CellCm,
		AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide), Terrain.World, ImpassableDropOff);
	TArray<uint8>& ShorePlane = OutPlanes.Shore;
	ShorePlane.SetNumUninitialized(static_cast<int64>(PaddedSide) * PaddedSide * 4);
	for (int32 Index = 0; Index < PaddedSide * PaddedSide; ++Index)
	{
		ShorePlane[Index * 4] = ShoreBand[Index];
		ShorePlane[Index * 4 + 1] = LandProximity[Index];
		ShorePlane[Index * 4 + 2] = TypeWeight.IsValidIndex(Index) ? TypeWeight[Index] : 255;
		ShorePlane[Index * 4 + 3] = ImpassableDropOff.IsValidIndex(Index) ? ImpassableDropOff[Index] : 0;
	}
	{
		// Issue #1119: what the shore-proximity plane holds for this block (LogAcWorldStream Verbose).
		uint8 GMin = 255;
		uint8 GMax = 0;
		int64 GNonZero = 0;
		for (const uint8 V : LandProximity)
		{
			GMin = FMath::Min(GMin, V);
			GMax = FMath::Max(GMax, V);
			GNonZero += (V != 0) ? 1 : 0;
		}
		UE_LOG(LogAcWorldStream, Verbose,
			TEXT("shore proximity landblock=0x%08X terrain_record=%d dim=%d cell_m=%.1f grid=%u padded=%d shoreline_texels=%d G[min=%u max=%u nonzero=%lld/%lld] bounds_cm=[%d..%d, %d..%d]"),
			Binding.BoundLandblock, Terrain.FindRendered(Binding.BoundLandblock) ? 1 : 0,
			Terrain.VertexDim, Terrain.CellSizeM, Binding.GridSide, PaddedSide, ShorelineTexels.Num(),
			static_cast<uint32>(GMin), static_cast<uint32>(GMax), GNonZero,
			static_cast<int64>(LandProximity.Num()),
			Binding.MinimumXcm, Binding.MaximumXcm, Binding.MinimumYcm, Binding.MaximumYcm);
	}
	// Reuse the shader's exact distance field for coastal tessellation. Open water needs none.
	if (!ShorelineTexels.IsEmpty() && AcWaterTerrainGrid::IsWaterTroughScanCompatible(Binding.GridSide))
	{
		OutPlanes.SurfProximity = MoveTemp(LandProximity);
	}
	OutPlanes.Side = PaddedSide;
	return true;
}

namespace
{
	// Pack one ACWM region's planes exactly as BuildResourcePlanes packs the bound
	// block (validity saturated 0/1 -> 0/255), or the "land" planes when the neighbour landblock
	// has no region: coverage 0 / validity 0 (no water, so the fade ramps to zero across the
	// joint), route boundary 0, shore 255 (far / no foam, matching the ACWM land-side value).
	void PackWaterRegionPlanes(
		const FAcWaterMaskRegionV1* Region, uint32 GridSide,
		TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
		TArray<uint8>& OutShoreBand)
	{
		const int32 SampleCount = static_cast<int32>(GridSide * GridSide);
		const bool bUsable = Region != nullptr && Region->GridSide == GridSide &&
			Region->Coverage.Num() == SampleCount && Region->Validity.Num() == SampleCount &&
			Region->RouteBoundary.Num() == SampleCount && Region->ShoreBand.Num() == SampleCount;
		OutCoverageValidity.SetNumUninitialized(SampleCount * 2);
		OutRouteBoundary.SetNumUninitialized(SampleCount);
		OutShoreBand.SetNumUninitialized(SampleCount);
		for (int32 Index = 0; Index < SampleCount; ++Index)
		{
			OutCoverageValidity[Index * 2] = bUsable ? Region->Coverage[Index] : 0;
			OutCoverageValidity[Index * 2 + 1] =
				(bUsable && Region->Validity[Index] != 0) ? 255 : 0;
			OutRouteBoundary[Index] = bUsable ? Region->RouteBoundary[Index] : 0;
			OutShoreBand[Index] = bUsable ? Region->ShoreBand[Index] : 255;
		}
	}
}

bool AcWaterBuild::BuildPaddedPlanes(const FTerrainView& Terrain,
	const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
	TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
	TArray<uint8>& OutShoreBand, TArray<uint8>& OutTypeWeight, FString& OutError)
{
	TArray<uint8> CenterCoverage;
	TArray<uint8> CenterRoute;
	TArray<uint8> CenterShore;
	if (!BuildResourcePlanes(
			Binding, CenterCoverage, CenterRoute, CenterShore, OutError))
	{
		OutCoverageValidity.Reset();
		OutRouteBoundary.Reset();
		OutShoreBand.Reset();
		OutTypeWeight.Reset();
		return false;
	}
	const int32 N = static_cast<int32>(Binding.GridSide);
	const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	const int32 M = N + 2 * G;
	OutCoverageValidity.SetNumZeroed(M * M * 2);
	OutRouteBoundary.SetNumZeroed(M * M);
	OutShoreBand.Init(255, M * M);
	OutTypeWeight.Init(255, M * M);
	// Both planes are row-major with row = AC +y and column = AC +x (region sample Y * GridSide
	// + X; the UV maps (x - MinimumXcm, y - MinimumYcm) onto (column, row)).
	auto CopyTexel = [&](TArray<uint8>& Dst, const TArray<uint8>& Src, int32 Bpt,
		int32 Dx0, int32 Dy0, int32 Sx0, int32 Sy0)
	{
		FMemory::Memcpy(Dst.GetData() + (static_cast<int64>(Dy0) * M + Dx0) * Bpt,
		                Src.GetData() + (static_cast<int64>(Sy0) * N + Sx0) * Bpt, Bpt);
	};
	for (int32 Row = 0; Row < N; ++Row)
	{
		FMemory::Memcpy(OutCoverageValidity.GetData() + (static_cast<int64>(Row + G) * M + G) * 2,
		                CenterCoverage.GetData() + static_cast<int64>(Row) * N * 2, static_cast<int64>(N) * 2);
		FMemory::Memcpy(OutRouteBoundary.GetData() + static_cast<int64>(Row + G) * M + G,
		                CenterRoute.GetData() + static_cast<int64>(Row) * N, N);
		FMemory::Memcpy(OutShoreBand.GetData() + static_cast<int64>(Row + G) * M + G,
		                CenterShore.GetData() + static_cast<int64>(Row) * N, N);
	}
	const int32 LbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Binding.BoundLandblock & 0xffu);
	// Issue #1164: which of the 3x3 blocks around the bound block fall back to their
	// terrain-derived planes (no ACWM region, record carries water). The centre block does so
	// exactly when the binding itself is terrain-derived. An ACWM block keeps its ACWM planes
	// except in its runtime-sea cells (#8572), which are derived like the sea blocks beside it.
	bool bDerived[3][3] = {};
	bDerived[1][1] = Binding.bTerrainDerived;
	TArray<uint8> NbCoverage;
	TArray<uint8> NbRoute;
	TArray<uint8> NbShore;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			if (Dx == 0 && Dy == 0) { continue; }
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			const bool bInWorld = NbX >= 0 && NbX <= 0xff && NbY >= 0 && NbY <= 0xff;
			const uint32 NbWord = bInWorld
				? ((static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY)) : 0u;
			const FAcWaterMaskRegionV1* Neighbour = bInWorld
				? Artifacts.GetMask().FindRegionByLandblock(NbWord) : nullptr;
			bDerived[Dy + 1][Dx + 1] = bInWorld && Neighbour == nullptr &&
				HasTerrainDerivedWater(Terrain, NbWord);
			PackWaterRegionPlanes(Neighbour, Binding.GridSide, NbCoverage, NbRoute, NbShore);
			// The neighbour strip facing this block: its last G columns/rows for a negative
			// offset, its first G for a positive one, the full N span along a shared axis.
			const int32 SrcX0 = (Dx < 0) ? N - G : 0;
			const int32 SrcY0 = (Dy < 0) ? N - G : 0;
			const int32 CountX = (Dx == 0) ? N : G;
			const int32 CountY = (Dy == 0) ? N : G;
			const int32 DstX0 = (Dx < 0) ? 0 : (Dx > 0 ? G + N : G);
			const int32 DstY0 = (Dy < 0) ? 0 : (Dy > 0 ? G + N : G);
			for (int32 Row = 0; Row < CountY; ++Row)
			{
				for (int32 Col = 0; Col < CountX; ++Col)
				{
					CopyTexel(OutCoverageValidity, NbCoverage, 2,
						DstX0 + Col, DstY0 + Row, SrcX0 + Col, SrcY0 + Row);
					CopyTexel(OutRouteBoundary, NbRoute, 1,
						DstX0 + Col, DstY0 + Row, SrcX0 + Col, SrcY0 + Row);
					CopyTexel(OutShoreBand, NbShore, 1,
						DstX0 + Col, DstY0 + Row, SrcX0 + Col, SrcY0 + Row);
				}
			}
		}
	}
	// Issue #1164: terrain-derived fill. Every padded texel whose block is derived takes the
	// bilinear water weight of the 9x9 vertex types at its centre (coverage), full validity, no
	// route boundary, and the per-type weight. The shore band then comes from a chamfer distance
	// transform to the nearest land texel (coverage < 128, ACWM or derived alike -- a 0x10 channel
	// beside sea is water, not shore) over the same 800 cm range the ACWM reader quantizes to, so a
	// derived edge fades and foams like an offline one.
	const TArray<bool> RuntimeSea = BuildRuntimeSeaTexels(Terrain, Binding);
	bool bAnyDerived = RuntimeSea.Contains(true);
	for (int32 By = 0; By < 3 && !bAnyDerived; ++By)
	{
		for (int32 Bx = 0; Bx < 3 && !bAnyDerived; ++Bx)
		{
			bAnyDerived |= bDerived[By][Bx];
		}
	}
	if (!bAnyDerived)
	{
		return true;
	}
	const double Width = FMath::Max(1.0, static_cast<double>(Binding.MaximumXcm - Binding.MinimumXcm));
	const double Height = FMath::Max(1.0, static_cast<double>(Binding.MaximumYcm - Binding.MinimumYcm));
	const double TexelXcm = Width / N;
	const double TexelYcm = Height / N;
	TArray<uint8> DerivedMask;
	DerivedMask.SetNumZeroed(M * M);
	for (int32 Row = 0; Row < M; ++Row)
	{
		// Which block band this row/column falls in: gutter below -> -1, interior -> 0, above -> +1.
		const int32 By = Row < G ? 0 : (Row < G + N ? 1 : 2);
		for (int32 Col = 0; Col < M; ++Col)
		{
			const int32 Bx = Col < G ? 0 : (Col < G + N ? 1 : 2);
			if (!bDerived[By][Bx] && !RuntimeSea[Row * M + Col])
			{
				continue;
			}
			const double Xcm = static_cast<double>(Binding.MinimumXcm) + (Col - G + 0.5) * TexelXcm;
			const double Ycm = static_cast<double>(Binding.MinimumYcm) + (Row - G + 0.5) * TexelYcm;
			float LandWeight = 1.0f;
			float TypeWeight = 0.0f;
			SampleTerrainDerivedWater(Terrain, Xcm, Ycm, LandWeight, TypeWeight);
			const int64 Index = static_cast<int64>(Row) * M + Col;
			OutCoverageValidity[Index * 2] = static_cast<uint8>(
				FMath::RoundToInt(255.0f * FMath::Clamp(1.0f - LandWeight, 0.0f, 1.0f)));
			OutCoverageValidity[Index * 2 + 1] = 255;
			OutRouteBoundary[Index] = 0;
			OutTypeWeight[Index] = static_cast<uint8>(
				FMath::RoundToInt(255.0f * FMath::Clamp(TypeWeight, 0.0f, 1.0f)));
			DerivedMask[Index] = 1;
		}
	}
	// Issue #8445: M_AcWaterSurface samples WaterShoreDistance.B (TypeWeight) bilinearly. Leaving
	// dry derived texels at 0 makes the 1-texel sea-to-dry seam interpolate from sea (102..255)
	// through the freshwater window (0.26..0.32) in AcShoreIceBandImpl, unmasking hard white
	// bank-frost ribbons along ocean coastlines in Winter. Dilate water-bearing type weights
	// outward into zero-valued derived texels across the shoreline blur + bilinear footprint so
	// sea edges stay >= 102 and freshwater edges stay 77, while dry non-derived neighbours never
	// bleed their ACWM 255 fill into derived blocks.
	TArray<uint8> SeedTypeWeight;
	SeedTypeWeight.SetNumUninitialized(M * M);
	for (int64 Index = 0; Index < static_cast<int64>(M) * M; ++Index)
	{
		const bool bIsWaterSeed = DerivedMask[Index] != 0
			? OutTypeWeight[Index] > 0
			: OutCoverageValidity[Index * 2] > 0 && OutTypeWeight[Index] > 0;
		SeedTypeWeight[Index] = bIsWaterSeed ? OutTypeWeight[Index] : 0;
	}
	TArray<uint8> NextTypeWeight;
	NextTypeWeight.SetNumUninitialized(M * M);
	constexpr int32 TypeWeightDilationPasses = 4;
	for (int32 Pass = 0; Pass < TypeWeightDilationPasses; ++Pass)
	{
		bool bAnyFilled = false;
		for (int32 Row = 0; Row < M; ++Row)
		{
			const int32 RowMin = FMath::Max(0, Row - 1);
			const int32 RowMax = FMath::Min(M - 1, Row + 1);
			for (int32 Col = 0; Col < M; ++Col)
			{
				const int64 Index = static_cast<int64>(Row) * M + Col;
				const uint8 Current = SeedTypeWeight[Index];
				if (Current > 0 || DerivedMask[Index] == 0)
				{
					NextTypeWeight[Index] = Current;
					continue;
				}
				uint8 Best = 0;
				const int32 ColMin = FMath::Max(0, Col - 1);
				const int32 ColMax = FMath::Min(M - 1, Col + 1);
				for (int32 NeighborRow = RowMin; NeighborRow <= RowMax; ++NeighborRow)
				{
					const int64 NeighborRowOffset = static_cast<int64>(NeighborRow) * M;
					for (int32 NeighborCol = ColMin; NeighborCol <= ColMax; ++NeighborCol)
					{
						Best = FMath::Max(Best, SeedTypeWeight[NeighborRowOffset + NeighborCol]);
					}
				}
				NextTypeWeight[Index] = Best;
				if (Best > 0)
				{
					OutTypeWeight[Index] = Best;
					bAnyFilled = true;
				}
			}
		}
		if (!bAnyFilled)
		{
			break;
		}
		Swap(SeedTypeWeight, NextTypeWeight);
	}
	// Chamfer (3x3, 1 / sqrt2) distance to land in texels, two passes. Texels beyond the padded
	// plane are unknown, so a distance near the outer gutter edge is an over-estimate; the
	// consumers only read the gutter's inner texels.
	const float Infinity = static_cast<float>(M) * 2.0f;
	const float Diagonal = FMath::Sqrt(2.0f);
	TArray<float> Distance;
	Distance.SetNumUninitialized(M * M);
	for (int64 Index = 0; Index < static_cast<int64>(M) * M; ++Index)
	{
		Distance[Index] = OutCoverageValidity[Index * 2] < 128 ? 0.0f : Infinity;
	}
	auto At = [&](int32 Row, int32 Col) -> float& { return Distance[static_cast<int64>(Row) * M + Col]; };
	for (int32 Row = 0; Row < M; ++Row)
	{
		for (int32 Col = 0; Col < M; ++Col)
		{
			float Value = At(Row, Col);
			if (Col > 0) { Value = FMath::Min(Value, At(Row, Col - 1) + 1.0f); }
			if (Row > 0)
			{
				Value = FMath::Min(Value, At(Row - 1, Col) + 1.0f);
				if (Col > 0) { Value = FMath::Min(Value, At(Row - 1, Col - 1) + Diagonal); }
				if (Col + 1 < M) { Value = FMath::Min(Value, At(Row - 1, Col + 1) + Diagonal); }
			}
			At(Row, Col) = Value;
		}
	}
	for (int32 Row = M - 1; Row >= 0; --Row)
	{
		for (int32 Col = M - 1; Col >= 0; --Col)
		{
			float Value = At(Row, Col);
			if (Col + 1 < M) { Value = FMath::Min(Value, At(Row, Col + 1) + 1.0f); }
			if (Row + 1 < M)
			{
				Value = FMath::Min(Value, At(Row + 1, Col) + 1.0f);
				if (Col > 0) { Value = FMath::Min(Value, At(Row + 1, Col - 1) + Diagonal); }
				if (Col + 1 < M) { Value = FMath::Min(Value, At(Row + 1, Col + 1) + Diagonal); }
			}
			At(Row, Col) = Value;
		}
	}
	const float TexelCm = static_cast<float>(FMath::Min(TexelXcm, TexelYcm));
	for (int64 Index = 0; Index < static_cast<int64>(M) * M; ++Index)
	{
		if (DerivedMask[Index] == 0)
		{
			continue;
		}
		if (OutCoverageValidity[Index * 2] < 128)
		{
			OutShoreBand[Index] = 255; // land side: far / no foam, the ACWM convention
			continue;
		}
		const float DistanceCm = Distance[Index] * TexelCm;
		OutShoreBand[Index] = static_cast<uint8>(FMath::Clamp(
			FMath::RoundToInt(DistanceCm * 255.0f / static_cast<float>(AcWaterTerrainGrid::TerrainDerivedShoreBandCm)),
			0, 255));
	}
	return true;
}

float AcWaterTerrainGrid::PaintedWaterShare(const uint8 (&Types)[4][2], const float (&OverlayShares)[4],
	float U, float V)
{
	// The material's gather (TERRAIN_BLEND_GATHER_HLSL): a weight per type, of which the two strongest are drawn.
	uint8 Found[8] = {};
	float Weights[8] = {};
	int32 Count = 0;
	for (int32 Slot = 0; Slot < 8; ++Slot)
	{
		const int32 Texel = Slot / 2;
		const float Bilinear = ((Texel & 1) ? U : 1.0f - U) * ((Texel >> 1) ? V : 1.0f - V);
		int32 Entry = 0;
		while (Entry < Count && Found[Entry] != Types[Texel][Slot & 1])
		{
			++Entry;
		}
		Count = FMath::Max(Count, Entry + 1);
		Found[Entry] = Types[Texel][Slot & 1];
		Weights[Entry] += Bilinear * ((Slot & 1) ? OverlayShares[Texel] : 1.0f - OverlayShares[Texel]);
	}
	int32 First = 0;
	int32 Second = INDEX_NONE;
	for (int32 Entry = 1; Entry < Count; ++Entry)
	{
		if (Weights[Entry] > Weights[First])
		{
			Second = First;
			First = Entry;
		}
		else if (Second == INDEX_NONE || Weights[Entry] > Weights[Second])
		{
			Second = Entry;
		}
	}
	const float SecondWeight = Second == INDEX_NONE ? 0.0f : Weights[Second];
	const float Water = (IsWaterTerrainType(Found[First]) ? Weights[First] : 0.0f) +
		(Second != INDEX_NONE && IsWaterTerrainType(Found[Second]) ? SecondWeight : 0.0f);
	return Water / (Weights[First] + SecondWeight); // the strongest of eight shares of one is never zero
}

bool AcWaterTerrainGrid::IsPaintedWaterVisible(float WaterShare, float RoadWeight)
{
	constexpr float WaterlineShare = 0.26f; // the middle of the material's 0.18 to 0.34 ramp
	return WaterShare * (1.0f - FMath::SmoothStep(0.02f, 0.25f, RoadWeight)) >= WaterlineShare;
}

void AcWaterTerrainGrid::BuildWaterLandProximityPlane(
	int32 PaddedSide, const TArray<FVector2f>& ShorelineTexels, TArray<uint8>& OutPlane)
{
	const int32 M = FMath::Max(0, PaddedSide);
	const int64 Count = static_cast<int64>(M) * M;
	if (ShorelineTexels.IsEmpty())
	{
		OutPlane.Init(0, Count);
		return;
	}
	OutPlane.SetNumUninitialized(Count);
	const float Reach = static_cast<float>(AcWaterTerrainGrid::WaterLandProximityReachTexels);
	const float ReachSq = Reach * Reach;
	// Scatter, not gather: a shoreline sample can only lower the distance of texels inside its
	// reach window, so each sample touches at most (2 * Reach + 1)^2 texels (~2.4k) instead of
	// every texel against every sample (~19 M for a 162-texel padded plane on the game thread).
	// The window is trimmed to the samples' actual reach: a sample is exact for the texels
	// within Reach, and any texel farther than that from every sample is 0 regardless.
	TArray<float> BestSq;
	BestSq.Init(ReachSq, Count);
	for (const FVector2f& V : ShorelineTexels)
	{
		const int32 Col0 = FMath::Max(0, FMath::FloorToInt(V.X - Reach));
		const int32 Col1 = FMath::Min(M - 1, FMath::CeilToInt(V.X + Reach));
		const int32 Row0 = FMath::Max(0, FMath::FloorToInt(V.Y - Reach));
		const int32 Row1 = FMath::Min(M - 1, FMath::CeilToInt(V.Y + Reach));
		if (Col0 > Col1 || Row0 > Row1)
		{
			continue;
		}
		for (int32 Row = Row0; Row <= Row1; ++Row)
		{
			const float Dy = static_cast<float>(Row) + 0.5f - V.Y;
			float* RowBest = BestSq.GetData() + static_cast<int64>(Row) * M;
			for (int32 Col = Col0; Col <= Col1; ++Col)
			{
				const float Dx = static_cast<float>(Col) + 0.5f - V.X;
				const float DistSq = Dx * Dx + Dy * Dy;
				if (DistSq < RowBest[Col])
				{
					RowBest[Col] = DistSq;
				}
			}
		}
	}
	for (int64 Index = 0; Index < Count; ++Index)
	{
		const float Proximity = 1.0f - FMath::Sqrt(BestSq[Index]) / Reach;
		OutPlane[Index] =
			static_cast<uint8>(FMath::RoundToInt(255.0f * FMath::Clamp(Proximity, 0.0f, 1.0f)));
	}
}

/** Issue #1119: the terrain waterline of the bound landblock and its eight neighbours as
 *  padded ownership-texel centres: every texel where the bilinear land weight (1 at a
 *  land-typed vertex, 0 at a water-typed one) crosses 0.5 against its right or lower
 *  neighbour. A missing bound block gives no samples (offshore). On a known block, a
 *  missing neighbour counts as land so the boundary still forms a waterline. */
static void CollectWaterShorelineTexels(const AcWaterBuild::FTerrain& Terrain,
	const FAcWaterTerrainOwnershipBindingV1& Binding, TArray<FVector2f>& OutTexels)
{
	OutTexels.Reset();
	const int32 Dim = Terrain.VertexDim;
	const float CellCm = Terrain.CellSizeM * 100.0f;
	if (Dim <= 1 || CellCm <= 0.0f || !Terrain.FindRendered(Binding.BoundLandblock))
	{
		return;
	}
	// Land weight (1 land, 0 water) on the 3x3-block vertex lattice: (3 * (Dim - 1) + 1) a side,
	// the bound block in the middle. A missing neighbour record is land.
	const int32 Cells = Dim - 1;
	const int32 LatticeSide = 3 * Cells + 1;
	TArray<float> Land;
	Land.Init(1.0f, LatticeSide * LatticeSide);
	const int32 LbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Binding.BoundLandblock & 0xffu);
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			const FAcLandblockTerrain* T = (NbX >= 0 && NbX <= 0xff && NbY >= 0 && NbY <= 0xff)
				? Terrain.FindRendered((static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY))
				: nullptr;
			if (!T || T->Terrain.Num() != Dim * Dim)
			{
				continue;
			}
			for (int32 Vx = 0; Vx < Dim; ++Vx)
			{
				for (int32 Vy = 0; Vy < Dim; ++Vy)
				{
					const uint8 Type = static_cast<uint8>((T->Terrain[Vx * Dim + Vy] >> 2) & 0x1f);
					const int32 Lx = (Dx + 1) * Cells + Vx;
					const int32 Ly = (Dy + 1) * Cells + Vy;
					Land[Ly * LatticeSide + Lx] = AcWaterTerrainGrid::IsWaterTerrainType(Type) ? 0.0f : 1.0f;
				}
			}
		}
	}
	// Ownership texel (col, row) <-> AC (x, y): column follows AC x, row follows AC y ascending
	// (ComputeWaterOwnershipUv; the gutter copy in BuildPaddedWaterOwnershipPlanes puts the
	// LbY - 1 neighbour in the low rows). Texel centre -> lattice coordinate: the bound block's
	// box spans N texels for Cells cells and sits Cells vertices into the lattice.
	const float Width = FMath::Max(1.0f, static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm));
	const float Height = FMath::Max(1.0f, static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm));
	const float BlockCm = static_cast<float>(Cells) * CellCm;
	const int32 N = static_cast<int32>(FMath::Max<uint32>(1u, Binding.GridSide));
	const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	const int32 M = N + 2 * G;
	const float BlockOriginXcm = static_cast<float>(LbX) * BlockCm;
	const float BlockOriginYcm = static_cast<float>(LbY) * BlockCm;
	auto LandWeightAt = [&](float Col, float Row)
	{
		const float Xcm = static_cast<float>(Binding.MinimumXcm) + (Col - G) / N * Width;
		const float Ycm = static_cast<float>(Binding.MinimumYcm) + (Row - G) / N * Height;
		const float U = FMath::Clamp((Xcm - BlockOriginXcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
		const float V = FMath::Clamp((Ycm - BlockOriginYcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
		const int32 U0 = FMath::Min(FMath::FloorToInt(U), LatticeSide - 2);
		const int32 V0 = FMath::Min(FMath::FloorToInt(V), LatticeSide - 2);
		const float Fu = U - U0;
		const float Fv = V - V0;
		const float L00 = Land[V0 * LatticeSide + U0];
		const float L10 = Land[V0 * LatticeSide + U0 + 1];
		const float L01 = Land[(V0 + 1) * LatticeSide + U0];
		const float L11 = Land[(V0 + 1) * LatticeSide + U0 + 1];
		return FMath::Lerp(FMath::Lerp(L00, L10, Fu), FMath::Lerp(L01, L11, Fu), Fv);
	};
	TArray<float> Weight;
	Weight.SetNumUninitialized(static_cast<int64>(M) * M);
	for (int32 Row = 0; Row < M; ++Row)
	{
		for (int32 Col = 0; Col < M; ++Col)
		{
			Weight[static_cast<int64>(Row) * M + Col] =
				LandWeightAt(static_cast<float>(Col) + 0.5f, static_cast<float>(Row) + 0.5f);
		}
	}
	for (int32 Row = 0; Row < M; ++Row)
	{
		for (int32 Col = 0; Col < M; ++Col)
		{
			const bool bLand = Weight[static_cast<int64>(Row) * M + Col] >= 0.5f;
			const bool bRightDiffers = Col + 1 < M &&
				(Weight[static_cast<int64>(Row) * M + Col + 1] >= 0.5f) != bLand;
			const bool bDownDiffers = Row + 1 < M &&
				(Weight[static_cast<int64>(Row + 1) * M + Col] >= 0.5f) != bLand;
			if (bRightDiffers || bDownDiffers)
			{
				OutTexels.Emplace(static_cast<float>(Col) + 0.5f, static_cast<float>(Row) + 0.5f);
			}
		}
	}
}

float AcWaterTerrainGrid::WaterMarshWeightForTerrainType(uint8 TerrainType)
{
	switch (TerrainType)
	{
	case 4:  // MarshSparseSwamp
	case 24: // Swamp
		return 1.0f;
	case 5:  // MudRichDirt
		return 0.72f;
	case 23: // SeaSlime
		return 0.65f;
	default:
		return 0.0f;
	}
}

static bool BuildWaterMarshAndFlowPlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding, int32 PaddedSide,
	int32 Dim, float CellCm,
	TFunctionRef<const FAcLandblockTerrain*(uint32)> LookupTerrain,
	TArray<uint8>& OutMarshPlane, TArray<uint8>& OutFlowPlane)
{
	OutMarshPlane.Reset();
	OutFlowPlane.Reset();
	if (PaddedSide <= 0 || Dim <= 1 || CellCm <= 0.0f || !LookupTerrain(Binding.BoundLandblock))
	{
		return false;
	}
	// Solve marsh/mud water tint and running-water flow mask on the 3x3-block vertex lattice
	// (identical to CollectWaterShorelineTexels): land vertices are Dirichlet boundaries pinned
	// to WaterMarshWeightForTerrainType, while water vertices relax with hydrology-aware decay:
	//   * Standing fresh water (0x11): slow decay (0.95) so swamp ponds stay murky across their body.
	//   * Running river water (0x10/0x16): faster decay (0.62) so narrow marshy coves/fingers stay
	//     swampy while the open flowing river channel dilutes cleanly to fresh river water.
	//   * Sea water (0x12..0x14): rapid decay (0.35).
	const int32 Cells = Dim - 1;
	const int32 LatticeSide = 3 * Cells + 1;
	const int32 LatticeCount = LatticeSide * LatticeSide;
	TArray<float> Marsh;
	TArray<float> Flow;
	TArray<uint8> WaterKind; // 0 = land, 1 = standing fresh, 2 = running river, 3 = sea
	Marsh.Init(0.0f, LatticeCount);
	Flow.Init(0.0f, LatticeCount);
	WaterKind.Init(0, LatticeCount);
	const int32 LbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Binding.BoundLandblock & 0xffu);
	bool bAnyMarsh = false;
	bool bAnyFlow = false;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			const FAcLandblockTerrain* T = (NbX >= 0 && NbX <= 0xff && NbY >= 0 && NbY <= 0xff)
				? LookupTerrain((static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY))
				: nullptr;
			if (!T || T->Terrain.Num() != Dim * Dim)
			{
				continue;
			}
			for (int32 Vx = 0; Vx < Dim; ++Vx)
			{
				for (int32 Vy = 0; Vy < Dim; ++Vy)
				{
					const uint8 Type = static_cast<uint8>((T->Terrain[Vx * Dim + Vy] >> 2) & 0x1f);
					const int32 Lx = (Dx + 1) * Cells + Vx;
					const int32 Ly = (Dy + 1) * Cells + Vy;
					const int32 Index = Ly * LatticeSide + Lx;
					if (AcWaterTerrainGrid::IsWaterTerrainType(Type))
					{
						Marsh[Index] = 0.0f;
						if (Type == 0x10 || Type == 0x16)
						{
							WaterKind[Index] = 2;
							Flow[Index] = 1.0f;
							bAnyFlow = true;
						}
						else if (Type == 0x11)
						{
							WaterKind[Index] = 1;
							Flow[Index] = 0.0f;
						}
						else
						{
							WaterKind[Index] = 3;
							Flow[Index] = 0.0f;
						}
					}
					else
					{
						const float Weight = AcWaterTerrainGrid::WaterMarshWeightForTerrainType(Type);
						WaterKind[Index] = 0;
						Marsh[Index] = Weight;
						Flow[Index] = 0.0f;
						bAnyMarsh |= (Weight > 0.0f);
					}
				}
			}
		}
	}
	OutMarshPlane.Init(0, static_cast<int64>(PaddedSide) * PaddedSide);
	OutFlowPlane.Init(0, static_cast<int64>(PaddedSide) * PaddedSide);
	if (!bAnyMarsh && !bAnyFlow)
	{
		return true;
	}
	if (bAnyMarsh)
	{
		TArray<float> Next = Marsh;
		// Keep relaxation strictly within the shared 1-block (Cells = 8) padding including the
		// 1-cell ownership gutter so adjacent landblock bindings see identical input neighborhoods
		// along shared borders and gutters (zero cross-landblock seam).
		const int32 RelaxationSteps = FMath::Max(1, Cells - 1);
		for (int32 Step = 0; Step < RelaxationSteps; ++Step)
		{
			for (int32 Ly = 0; Ly < LatticeSide; ++Ly)
			{
				for (int32 Lx = 0; Lx < LatticeSide; ++Lx)
				{
					const int32 Index = Ly * LatticeSide + Lx;
					const uint8 Kind = WaterKind[Index];
					if (Kind == 0)
					{
						Next[Index] = Marsh[Index];
						continue;
					}
					const float Decay = (Kind == 1) ? 0.95f : (Kind == 2 ? 0.62f : 0.35f);
					float Sum = 0.0f;
					int32 Count = 0;
					if (Lx > 0) { Sum += Marsh[Index - 1]; ++Count; }
					if (Lx + 1 < LatticeSide) { Sum += Marsh[Index + 1]; ++Count; }
					if (Ly > 0) { Sum += Marsh[Index - LatticeSide]; ++Count; }
					if (Ly + 1 < LatticeSide) { Sum += Marsh[Index + LatticeSide]; ++Count; }
					Next[Index] = Count > 0 ? (Sum / static_cast<float>(Count)) * Decay : 0.0f;
				}
			}
			Swap(Marsh, Next);
		}
	}
	const float Width = FMath::Max(1.0f, static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm));
	const float Height = FMath::Max(1.0f, static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm));
	const float BlockCm = static_cast<float>(Cells) * CellCm;
	const int32 N = static_cast<int32>(FMath::Max<uint32>(1u, Binding.GridSide));
	const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	const float BlockOriginXcm = static_cast<float>(LbX) * BlockCm;
	const float BlockOriginYcm = static_cast<float>(LbY) * BlockCm;
	for (int32 Row = 0; Row < PaddedSide; ++Row)
	{
		const float Ycm = static_cast<float>(Binding.MinimumYcm) +
			(static_cast<float>(Row) + 0.5f - G) / N * Height;
		const float V = FMath::Clamp((Ycm - BlockOriginYcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
		const int32 V0 = FMath::Min(FMath::FloorToInt(V), LatticeSide - 2);
		const float Fv = V - V0;
		for (int32 Col = 0; Col < PaddedSide; ++Col)
		{
			const float Xcm = static_cast<float>(Binding.MinimumXcm) +
				(static_cast<float>(Col) + 0.5f - G) / N * Width;
			const float U = FMath::Clamp((Xcm - BlockOriginXcm) / CellCm + Cells, 0.0f, LatticeSide - 1.0f);
			const int32 U0 = FMath::Min(FMath::FloorToInt(U), LatticeSide - 2);
			const float Fu = U - U0;
			const int64 OutIdx = static_cast<int64>(Row) * PaddedSide + Col;
			if (bAnyMarsh)
			{
				const float M00 = Marsh[V0 * LatticeSide + U0];
				const float M10 = Marsh[V0 * LatticeSide + U0 + 1];
				const float M01 = Marsh[(V0 + 1) * LatticeSide + U0];
				const float M11 = Marsh[(V0 + 1) * LatticeSide + U0 + 1];
				const float Value = FMath::Lerp(FMath::Lerp(M00, M10, Fu), FMath::Lerp(M01, M11, Fu), Fv);
				OutMarshPlane[OutIdx] = static_cast<uint8>(
					FMath::RoundToInt(255.0f * FMath::Clamp(Value, 0.0f, 1.0f)));
			}
			if (bAnyFlow)
			{
				const float F00 = Flow[V0 * LatticeSide + U0];
				const float F10 = Flow[V0 * LatticeSide + U0 + 1];
				const float F01 = Flow[(V0 + 1) * LatticeSide + U0];
				const float F11 = Flow[(V0 + 1) * LatticeSide + U0 + 1];
				const float FlowVal = FMath::Lerp(FMath::Lerp(F00, F10, Fu), FMath::Lerp(F01, F11, Fu), Fv);
				OutFlowPlane[OutIdx] = static_cast<uint8>(
					FMath::RoundToInt(255.0f * FMath::Clamp(FlowVal, 0.0f, 1.0f)));
			}
		}
	}
	return true;
}

void AcWaterTerrainGrid::ComputeWaterOwnershipUv(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	FLinearColor& OutScale, FLinearColor& OutOffset)
{
	const float Width = FMath::Max(1.0f, static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm));
	const float Height = FMath::Max(1.0f, static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm));
	// Block box -> [0,1] (the y axis is negated: UE y = -AC y), then into the padded interior:
	// uv' = uv * N/(N+2G) + G/(N+2G), applied per axis to the affine scale/offset pair.
	const float N = static_cast<float>(FMath::Max<uint32>(1u, Binding.GridSide));
	const float G = static_cast<float>(AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide));
	const float K = N / (N + 2.0f * G);
	const float B = G / (N + 2.0f * G);
	OutScale = FLinearColor(K / Width, -K / Height, 0.0f, 0.0f);
	OutOffset = FLinearColor(
		-static_cast<float>(Binding.MinimumXcm) / Width * K + B,
		-static_cast<float>(Binding.MinimumYcm) / Height * K + B, 0.0f, 0.0f);
}

bool UAcWorldStreamer::CommitWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration,
	FString& OutError)
{
	check(IsInGameThread());
	if (!IsWaterOwnershipBindingCurrent(Binding, Artifacts, CandidateGeneration) ||
		!WaterOwnership->HasResources(Binding))
	{
		OutError = TEXT("dedicated water commit requires current staged terrain ownership");
		return false;
	}
	return WaterOwnership->CommitDedicated(Binding, OutError);
}

bool UAcWorldStreamer::RestoreWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding, FString& OutError)
{
	return WaterOwnership->Restore(Binding, OutError);
}

bool UAcWorldStreamer::CanRestoreWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	return WaterOwnership->CanRestore(Binding);
}

bool UAcWorldStreamer::IsWaterOwnershipDedicated(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	return WaterOwnership->IsDedicated(Binding);
}

bool UAcWorldStreamer::GetWaterOwnershipTextures(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	UTexture2D*& OutCoverageValidity, UTexture2D*& OutRouteBoundary,
	UTexture2D*& OutShoreDistance) const
{
	return WaterOwnership->GetTextures(
		Binding, OutCoverageValidity, OutRouteBoundary, OutShoreDistance);
}

FLinearColor UAcWorldStreamer::GetWaterNeighborOwners(uint32 BoundLandblock) const
{
	return WaterOwnership->GetNeighborOwners(BoundLandblock);
}

bool UAcWorldStreamer::ReleaseWaterOwnershipResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	return WaterOwnership->Release(Binding);
}
