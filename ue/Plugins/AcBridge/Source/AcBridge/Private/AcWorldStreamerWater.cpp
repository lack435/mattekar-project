// ============================================================================
// Water-terrain ownership: ADR 0031 exact TerrainClassic inverse, staging,
// commit/restore, neighbor bits, lifecycle sink, and the rendition participant.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "AcGroundWindow.h"
#include "AcWorldStreamerWaterParticipants.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcObjectMirror.h"
#include "AcCharacterPresentationDomain.h"
#include "AcEffectsDomain.h"
#include "AcPresentationFrameDomain.h"
#include "AcFrameContext.h"
#include "MattekarRenditionSubsystem.h"

#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Components/MeshComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"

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

void UAcWorldStreamer::RegisterWaterRenditionParticipant()
{
	if (!RenditionSubsystem || WaterRenditionParticipant.IsValid()) { return; }
	TSharedRef<FAcTerrainWaterRenditionParticipant> Participant =
		MakeShared<FAcTerrainWaterRenditionParticipant>(*this);
	FString Error;
	if (!RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("Terrain-water rendition participant registration failed: %s"), *Error);
		return;
	}
	WaterRenditionParticipant = Participant;
}

void UAcWorldStreamer::UnregisterWaterRenditionParticipant()
{
	if (!RenditionSubsystem || !WaterRenditionParticipant.IsValid()) { return; }
	FString Error;
	if (!RenditionSubsystem->UnregisterParticipant(
			WaterRenditionParticipant->GetParticipantId(), Error))
	{
		UE_LOG(LogAcWorldStream, Warning,
			TEXT("Terrain-water rendition participant unregistration failed: %s"), *Error);
	}
	WaterRenditionParticipant.Reset();
}

void UAcWorldStreamer::SetWaterLifecycleSink(
	TFunction<bool(const FAcWaterLandblockLifecycleEventV1&)> InSink)
{
	check(IsInGameThread());
	WaterLifecycleSink = MoveTemp(InSink);
}

void UAcWorldStreamer::ClearWaterLifecycleSink()
{
	check(IsInGameThread());
	WaterLifecycleSink = {};
}

bool UAcWorldStreamer::PublishWaterLifecycle(
	EAcWaterLandblockLifecycleV1 Kind, uint32 Landblock, uint64 StreamGeneration)
{
	if (!WaterLifecycleSink) { return true; }
	return WaterLifecycleSink({Kind, Landblock, StreamGeneration});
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
	const uint64 Result = NextWaterOwnerEpoch++;
	if (NextWaterOwnerEpoch == 0) { NextWaterOwnerEpoch = 1; }
	return Result != 0 ? Result : AllocateWaterOwnerEpoch();
}

bool UAcWorldStreamer::PrepareWaterOwnershipBinding(
	const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
	uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
	FString& OutError)
{
	check(IsInGameThread());
	const TWeakObjectPtr<AActor>* Terrain = TerrainActors.Find(BoundLandblock);
	const uint64 StreamGeneration = TerrainStreamGenerations.FindRef(BoundLandblock);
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
	const TWeakObjectPtr<AActor>* Terrain = TerrainActors.Find(Binding.BoundLandblock);
	return Binding.IsPreparedTerrainClassic() && Terrain != nullptr && Terrain->IsValid() &&
		IsLandblockRealized(Binding.BoundLandblock, false, 0) &&
		TerrainStreamGenerations.FindRef(Binding.BoundLandblock) == Binding.StreamGeneration &&
		CandidateGeneration == Binding.CandidateGeneration &&
		Artifacts.GetMask().GetArtifactIdentity() == Binding.AcwmArtifactIdentity;
}

bool UAcWorldStreamer::HasWaterOwnershipResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	const FAcWaterOwnershipResourceState* State =
		WaterOwnershipResourceStates.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Coverage =
		WaterCoverageValidityTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Boundary =
		WaterRouteBoundaryTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Shore =
		WaterShoreDistanceTextures.Find(Binding.BoundLandblock);
	return State != nullptr && Coverage != nullptr && Coverage->Get() != nullptr &&
		Boundary != nullptr && Boundary->Get() != nullptr &&
		Shore != nullptr && Shore->Get() != nullptr &&
		State->AcwmArtifactIdentity == Binding.AcwmArtifactIdentity &&
		State->CandidateGeneration == Binding.CandidateGeneration &&
		State->StreamGeneration == Binding.StreamGeneration &&
		State->OwnerEpoch == Binding.OwnerEpoch;
}

void UAcWorldStreamer::RemoveWaterOwnershipResources(uint32 BoundLandblock)
{
	const bool bHadResources = WaterOwnershipResourceStates.Contains(BoundLandblock);
	if (FAcWaterOwnershipResourceState* State = WaterOwnershipResourceStates.Find(BoundLandblock))
	{
		if (State->bDedicated && State->TerrainSurface.IsValid())
		{
			if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(State->TerrainSurface->GetMaterial(0)))
			{
				Material->SetScalarParameterValue(TEXT("WaterDedicatedOwner"), 0.0f);
			}
		}
	}
	WaterOwnershipResourceStates.Remove(BoundLandblock);
	WaterCoverageValidityTextures.Remove(BoundLandblock);
	WaterRouteBoundaryTextures.Remove(BoundLandblock);
	WaterShoreDistanceTextures.Remove(BoundLandblock);
	if (bHadResources && ++WaterOwnershipRevision == 0) { WaterOwnershipRevision = 1; }
}

bool UAcWorldStreamer::BuildWaterOwnershipResourcePlanes(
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

bool UAcWorldStreamer::StageWaterOwnershipResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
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
	if (!WaterOwnershipResourceStates.Contains(Binding.BoundLandblock) &&
		WaterOwnershipResourceStates.Num() >= MaximumWaterOwnershipResourceLandblocks)
	{
		OutError = TEXT("water ownership resource landblock bound exceeded");
		return false;
	}
	TArray<uint8> CoverageValidity;
	TArray<uint8> RouteBoundary;
	TArray<uint8> ShoreBand;
	TArray<uint8> TypeWeight;
	if (!BuildPaddedWaterOwnershipPlanes(
			Binding, Artifacts, CoverageValidity, RouteBoundary, ShoreBand, TypeWeight, OutError))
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
		2 * WaterOwnershipGutter(Binding.GridSide);
	UTexture2D* CoverageTexture = AcWorldStreamerPrivate::MakeControlTexture(
		PaddedSide, CoverageValidity.GetData(), 2, false);
	UTexture2D* BoundaryTexture = AcWorldStreamerPrivate::MakeControlTexture(
		PaddedSide, RouteBoundary.GetData(), 1, false);
	// Issue #1119: the shore texture carries the ACWM shore band in R and the runtime
	// shore-proximity plane in G (see the header). No terrain record for this block -> G = 255
	// everywhere (every edge counts as a shore, the pre-#1119 read).
	TArray<FVector2f> ShorelineTexels;
	TArray<uint8> LandProximity;
	if (CollectWaterShorelineTexels(Binding, ShorelineTexels))
	{
		BuildWaterLandProximityPlane(PaddedSide, ShorelineTexels, LandProximity);
	}
	else
	{
		LandProximity.Init(255, static_cast<int64>(PaddedSide) * PaddedSide);
	}
	// Issue #1164: the shore texture is RGBA8 -- R the shore band, G the shore proximity, B the
	// per-texel wave/foam TYPE WEIGHT (255 on every ACWM texel so the offline bodies are unchanged;
	// the per-type weight on terrain-derived texels, bilinear across a type boundary so deep sea
	// ramps into shallows into standing water instead of switching recipe at a hard edge), A 255.
	TArray<uint8> ShorePlane;
	ShorePlane.SetNumUninitialized(static_cast<int64>(PaddedSide) * PaddedSide * 4);
	for (int32 Index = 0; Index < PaddedSide * PaddedSide; ++Index)
	{
		ShorePlane[Index * 4] = ShoreBand[Index];
		ShorePlane[Index * 4 + 1] = LandProximity[Index];
		ShorePlane[Index * 4 + 2] = TypeWeight.IsValidIndex(Index) ? TypeWeight[Index] : 255;
		ShorePlane[Index * 4 + 3] = 255;
	}
	UTexture2D* ShoreTexture = AcWorldStreamerPrivate::MakeControlTexture(
		PaddedSide, ShorePlane.GetData(), 4, false);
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
			Binding.BoundLandblock, WorldTerrain.Contains(Binding.BoundLandblock) ? 1 : 0,
			WorldVertexDim, WorldCellSizeM, Binding.GridSide, PaddedSide, ShorelineTexels.Num(),
			static_cast<uint32>(GMin), static_cast<uint32>(GMax), GNonZero,
			static_cast<int64>(LandProximity.Num()),
			Binding.MinimumXcm, Binding.MaximumXcm, Binding.MinimumYcm, Binding.MaximumYcm);
	}
	if (CoverageTexture == nullptr || BoundaryTexture == nullptr || ShoreTexture == nullptr)
	{
		OutError = TEXT("water ownership resource texture allocation failed");
		return false;
	}
	RemoveWaterOwnershipResources(Binding.BoundLandblock);
	FAcWaterOwnershipResourceState& State =
		WaterOwnershipResourceStates.Add(Binding.BoundLandblock);
	State.AcwmArtifactIdentity = Binding.AcwmArtifactIdentity;
	State.CandidateGeneration = Binding.CandidateGeneration;
	State.StreamGeneration = Binding.StreamGeneration;
	State.OwnerEpoch = Binding.OwnerEpoch;
	WaterCoverageValidityTextures.Add(Binding.BoundLandblock, CoverageTexture);
	WaterRouteBoundaryTextures.Add(Binding.BoundLandblock, BoundaryTexture);
	WaterShoreDistanceTextures.Add(Binding.BoundLandblock, ShoreTexture);
	if (!WriteWaterOwnershipMaterialState(Binding, State, false, OutError))
	{
		RemoveWaterOwnershipResources(Binding.BoundLandblock);
		return false;
	}
	if (++WaterOwnershipRevision == 0) { WaterOwnershipRevision = 1; }
	return true;
}

namespace
{
	// Pack one ACWM region's planes exactly as BuildWaterOwnershipResourcePlanes packs the bound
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

bool UAcWorldStreamer::BuildPaddedWaterOwnershipPlanes(
	const FAcWaterTerrainOwnershipBindingV1& Binding, const FAcWaterArtifactGroup& Artifacts,
	TArray<uint8>& OutCoverageValidity, TArray<uint8>& OutRouteBoundary,
	TArray<uint8>& OutShoreBand, TArray<uint8>& OutTypeWeight, FString& OutError) const
{
	TArray<uint8> CenterCoverage;
	TArray<uint8> CenterRoute;
	TArray<uint8> CenterShore;
	if (!BuildWaterOwnershipResourcePlanes(
			Binding, CenterCoverage, CenterRoute, CenterShore, OutError))
	{
		OutCoverageValidity.Reset();
		OutRouteBoundary.Reset();
		OutShoreBand.Reset();
		OutTypeWeight.Reset();
		return false;
	}
	const int32 N = static_cast<int32>(Binding.GridSide);
	const int32 G = WaterOwnershipGutter(Binding.GridSide);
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
	// exactly when the binding itself is terrain-derived; an ACWM centre keeps its ACWM planes
	// even where its own record carries sea texels (the offline region is the one owner there).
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
				HasTerrainDerivedWater(NbWord);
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
	bool bAnyDerived = false;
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
			if (!bDerived[By][Bx])
			{
				continue;
			}
			const double Xcm = static_cast<double>(Binding.MinimumXcm) + (Col - G + 0.5) * TexelXcm;
			const double Ycm = static_cast<double>(Binding.MinimumYcm) + (Row - G + 0.5) * TexelYcm;
			float LandWeight = 1.0f;
			float TypeWeight = 0.0f;
			SampleTerrainDerivedWater(Xcm, Ycm, LandWeight, TypeWeight);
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
			FMath::RoundToInt(DistanceCm * 255.0f / static_cast<float>(TerrainDerivedShoreBandCm)),
			0, 255));
	}
	return true;
}

void UAcWorldStreamer::BuildWaterLandProximityPlane(
	int32 PaddedSide, const TArray<FVector2f>& ShorelineTexels, TArray<uint8>& OutPlane)
{
	const int32 M = FMath::Max(0, PaddedSide);
	const int64 Count = static_cast<int64>(M) * M;
	OutPlane.SetNumUninitialized(Count);
	const float Reach = static_cast<float>(WaterLandProximityReachTexels);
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

bool UAcWorldStreamer::CollectWaterShorelineTexels(
	const FAcWaterTerrainOwnershipBindingV1& Binding, TArray<FVector2f>& OutTexels) const
{
	OutTexels.Reset();
	const int32 Dim = WorldVertexDim;
	const float CellCm = WorldCellSizeM * 100.0f;
	if (Dim <= 1 || CellCm <= 0.0f || !WorldTerrain.Contains(Binding.BoundLandblock))
	{
		return false;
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
				? WorldTerrain.Find((static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY))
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
					Land[Ly * LatticeSide + Lx] = IsWaterTerrainType(Type) ? 0.0f : 1.0f;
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
	const int32 G = WaterOwnershipGutter(Binding.GridSide);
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
	return true;
}

void UAcWorldStreamer::ComputeWaterOwnershipUv(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	FLinearColor& OutScale, FLinearColor& OutOffset)
{
	const float Width = FMath::Max(1.0f, static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm));
	const float Height = FMath::Max(1.0f, static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm));
	// Block box -> [0,1] (the y axis is negated: UE y = -AC y), then into the padded interior:
	// uv' = uv * N/(N+2G) + G/(N+2G), applied per axis to the affine scale/offset pair.
	const float N = static_cast<float>(FMath::Max<uint32>(1u, Binding.GridSide));
	const float G = static_cast<float>(WaterOwnershipGutter(Binding.GridSide));
	const float K = N / (N + 2.0f * G);
	const float B = G / (N + 2.0f * G);
	OutScale = FLinearColor(K / Width, -K / Height, 0.0f, 0.0f);
	OutOffset = FLinearColor(
		-static_cast<float>(Binding.MinimumXcm) / Width * K + B,
		-static_cast<float>(Binding.MinimumYcm) / Height * K + B, 0.0f, 0.0f);
}

UMaterialInstanceDynamic* UAcWorldStreamer::ResolveWaterTerrainMid(uint32 BoundLandblock, FAcWaterOwnershipResourceState& State)
{
	AActor* Actor = GetTerrainActorForBiome(BoundLandblock);
	// Regional dressing and shader tier changes can replace slot zero while this binding is live.
	UMeshComponent* Mesh = State.TerrainSurface.Get();
	if (Actor && (!Mesh || Mesh->GetOwner() != Actor))
	{
		Mesh = Actor->FindComponentByClass<UMeshComponent>();
		State.TerrainSurface = Mesh;
	}
	if (!Mesh)
	{
		return nullptr;
	}
	if (UMaterialInstanceDynamic* Existing = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))
	{
		return Existing;
	}
	UMaterialInterface* Parent = Mesh->GetMaterial(0);
	if (!Parent)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Parent, Mesh);
	if (Mid)
	{
		Mesh->SetMaterial(0, Mid);
	}
	return Mid;
}

bool UAcWorldStreamer::WriteWaterOwnershipMaterialState(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	FAcWaterOwnershipResourceState& State, bool bDedicated, FString& OutError)
{
	OutError.Reset();
	UMaterialInstanceDynamic* Mid = ResolveWaterTerrainMid(Binding.BoundLandblock, State);
	const TObjectPtr<UTexture2D>* Coverage =
		WaterCoverageValidityTextures.Find(Binding.BoundLandblock);
	const TObjectPtr<UTexture2D>* Boundary =
		WaterRouteBoundaryTextures.Find(Binding.BoundLandblock);
	if (!Mid || !Coverage || !Coverage->Get() || !Boundary || !Boundary->Get())
	{
		OutError = TEXT("water ownership material binding requires terrain MID and exact textures");
		return false;
	}
	float ExistingOwner = 0.0f;
	if (!Mid->GetScalarParameterValue(
			FMaterialParameterInfo(TEXT("WaterDedicatedOwner")), ExistingOwner))
	{
		OutError = TEXT("terrain material lacks the ADR 0031 WaterDedicatedOwner parameter");
		return false;
	}
	const float Width = static_cast<float>(Binding.MaximumXcm - Binding.MinimumXcm);
	const float Height = static_cast<float>(Binding.MaximumYcm - Binding.MinimumYcm);
	if (Width <= 0.0f || Height <= 0.0f)
	{
		OutError = TEXT("water ownership material transform is empty");
		return false;
	}
	Mid->SetTextureParameterValue(TEXT("WaterCoverageValidity"), Coverage->Get());
	Mid->SetTextureParameterValue(TEXT("WaterRouteBoundary"), Boundary->Get());
	FLinearColor OwnershipScale;
	FLinearColor OwnershipOffset;
	ComputeWaterOwnershipUv(Binding, OwnershipScale, OwnershipOffset);
	Mid->SetVectorParameterValue(TEXT("WaterOwnershipScaleOffset"), FLinearColor(
		OwnershipScale.R, OwnershipScale.G, OwnershipOffset.R, OwnershipOffset.G));
	Mid->SetVectorParameterValue(TEXT("WaterOwnershipScale"), OwnershipScale);
	Mid->SetVectorParameterValue(TEXT("WaterOwnershipOffset"), OwnershipOffset);
	Mid->SetScalarParameterValue(TEXT("WaterDedicatedOwner"), bDedicated ? 1.0f : 0.0f);
	State.bDedicated = bDedicated;
	// Ownership-cut diagnostic (the #1009 invisible-water regression was silent end to end):
	// which terrain MID received the owner write and the mapping constants the splat shader uses.
	UE_LOG(LogAcWorldStream, Verbose,
		TEXT("water ownership diag landblock=0x%08X dedicated=%d mid=%s parent=%s ")
		TEXT("scale=(%.6f,%.6f) offset=(%.6f,%.6f) grid=%u gutter=%d"),
		Binding.BoundLandblock, bDedicated ? 1 : 0, *Mid->GetName(),
		Mid->Parent ? *Mid->Parent->GetName() : TEXT("null"),
		OwnershipScale.R, OwnershipScale.G, OwnershipOffset.R, OwnershipOffset.G,
		Binding.GridSide, WaterOwnershipGutter(Binding.GridSide));
	return true;
}

bool UAcWorldStreamer::CommitWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	const FAcWaterArtifactGroup& Artifacts, uint64 CandidateGeneration,
	FString& OutError)
{
	check(IsInGameThread());
	if (!IsWaterOwnershipBindingCurrent(Binding, Artifacts, CandidateGeneration) ||
		!HasWaterOwnershipResources(Binding))
	{
		OutError = TEXT("dedicated water commit requires current staged terrain ownership");
		return false;
	}
	FAcWaterOwnershipResourceState& State =
		WaterOwnershipResourceStates.FindChecked(Binding.BoundLandblock);
	const bool bWasDedicated = State.bDedicated;
	if (!WriteWaterOwnershipMaterialState(Binding, State, true, OutError))
	{
		return false;
	}
	if (!bWasDedicated && ++WaterOwnershipRevision == 0) { WaterOwnershipRevision = 1; }
	return true;
}

bool UAcWorldStreamer::RestoreWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding, FString& OutError)
{
	check(IsInGameThread());
	OutError.Reset();
	FAcWaterOwnershipResourceState* State =
		WaterOwnershipResourceStates.Find(Binding.BoundLandblock);
	if (!State || !HasWaterOwnershipResources(Binding))
	{
		return true;
	}
	const bool bWasDedicated = State->bDedicated;
	if (!WriteWaterOwnershipMaterialState(Binding, *State, false, OutError))
	{
		return false;
	}
	if (bWasDedicated && ++WaterOwnershipRevision == 0) { WaterOwnershipRevision = 1; }
	return true;
}

bool UAcWorldStreamer::CanRestoreWaterOwnershipBinding(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	check(IsInGameThread());
	FAcWaterOwnershipResourceState* State =
		WaterOwnershipResourceStates.Find(Binding.BoundLandblock);
	if (!State || !HasWaterOwnershipResources(Binding))
	{
		return true;
	}
	UMaterialInstanceDynamic* Mid = ResolveWaterTerrainMid(Binding.BoundLandblock, *State);
	float Owner = 0.0f;
	return Mid && Mid->GetScalarParameterValue(
		FMaterialParameterInfo(TEXT("WaterDedicatedOwner")), Owner);
}

bool UAcWorldStreamer::IsWaterOwnershipDedicated(
	const FAcWaterTerrainOwnershipBindingV1& Binding) const
{
	const FAcWaterOwnershipResourceState* State =
		WaterOwnershipResourceStates.Find(Binding.BoundLandblock);
	return State && HasWaterOwnershipResources(Binding) && State->bDedicated;
}

bool UAcWorldStreamer::GetWaterOwnershipTextures(
	const FAcWaterTerrainOwnershipBindingV1& Binding,
	UTexture2D*& OutCoverageValidity, UTexture2D*& OutRouteBoundary,
	UTexture2D*& OutShoreDistance) const
{
	OutCoverageValidity = nullptr;
	OutRouteBoundary = nullptr;
	OutShoreDistance = nullptr;
	if (!HasWaterOwnershipResources(Binding))
	{
		return false;
	}
	OutCoverageValidity = WaterCoverageValidityTextures.FindChecked(Binding.BoundLandblock).Get();
	OutRouteBoundary = WaterRouteBoundaryTextures.FindChecked(Binding.BoundLandblock).Get();
	OutShoreDistance = WaterShoreDistanceTextures.FindChecked(Binding.BoundLandblock).Get();
	return OutCoverageValidity != nullptr && OutRouteBoundary != nullptr &&
		OutShoreDistance != nullptr;
}

FLinearColor UAcWorldStreamer::GetWaterNeighborOwners(uint32 BoundLandblock) const
{
	auto IsDedicated = [this](int32 X, int32 Y)
	{
		if (X < 0 || X > 0xff || Y < 0 || Y > 0xff)
		{
			return 0.0f;
		}
		const uint32 Word = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
		const FAcWaterOwnershipResourceState* Neighbor = WaterOwnershipResourceStates.Find(Word);
		return Neighbor && Neighbor->bDedicated ? 1.0f : 0.0f;
	};
	const int32 X = static_cast<int32>((BoundLandblock >> 8) & 0xff);
	const int32 Y = static_cast<int32>(BoundLandblock & 0xff);
	return FLinearColor(
		IsDedicated(X - 1, Y), IsDedicated(X + 1, Y),
		IsDedicated(X, Y - 1), IsDedicated(X, Y + 1));
}

bool UAcWorldStreamer::ReleaseWaterOwnershipResources(
	const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	check(IsInGameThread());
	if (HasWaterOwnershipResources(Binding))
	{
		FString RestoreError;
		if (!RestoreWaterOwnershipBinding(Binding, RestoreError))
		{
			return false;
		}
		RemoveWaterOwnershipResources(Binding.BoundLandblock);
	}
	return true;
}
