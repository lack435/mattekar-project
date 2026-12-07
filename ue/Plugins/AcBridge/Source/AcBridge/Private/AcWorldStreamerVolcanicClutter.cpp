#include "AcWorldStreamerVolcanicClutter.h"

#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "AcWorldStreamerTypes.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Math/RotationMatrix.h"
#include "Math/UnrealMathUtility.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

static constexpr uint8 VolcanicObsidianTypeId = 6;
static constexpr uint8 VolcanicAshTypeId = 26;
static constexpr uint8 VolcanicLavaTypeId = 25;
static constexpr uint8 VolcanicTransitionTypeId = 14;
static constexpr uint8 WaterTypeMin = 16;
static constexpr uint8 WaterTypeMax = 20;

static constexpr int32 GridCellsPerSide = 44;
static constexpr float RoadRejectThreshold = 0.05f;
static constexpr float MaxSlopeCos = 0.55f;         // ~56 deg max slope (covers steep volcanic cones)
static constexpr float ScoriaMaxSlopeCos = 0.62f;   // ~51 deg max slope for ankle-high scoria clusters
static constexpr float CrustMinSlopeCos = 0.985f;   // ~10 deg min slope so slabs accentuate ridges/flanks
static constexpr float CrustCellEdgeMargin = 0.09f; // Keep wider crust slabs off sharp 24 m cell creases
static constexpr float SurfaceSinkCm = 1.6f;
static constexpr float CrustSinkCm = 3.0f;
static constexpr int32 StartCullDistanceCm = 9500;
static constexpr int32 EndCullDistanceCm = 15000;

static uint32 HashClutterSite(uint32 LandblockWord, uint32 Salt)
{
	uint32 Value = (LandblockWord * 0x9E3779B1u) ^ (Salt * 0x85EBCA6Bu);
	Value ^= Value >> 16;
	Value *= 0x7FEB352Du;
	Value ^= Value >> 15;
	Value *= 0x846CA68Bu;
	Value ^= Value >> 16;
	return Value;
}

static float HashToUnitFloat(uint32 Hash)
{
	return static_cast<float>(Hash & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

static bool IsWaterTerrainType(uint8 TypeId)
{
	return TypeId >= WaterTypeMin && TypeId <= WaterTypeMax;
}

int32 AcVolcanicAshClutter::SelectClutterKind(uint8 BaseType, uint8 OverlayType, float Share,
	float RoadWeight, float NormalZ, float EllipseDistSq, float KindRoll)
{
	if (RoadWeight >= RoadRejectThreshold || NormalZ < MaxSlopeCos || EllipseDistSq > 0.96f)
	{
		return -1;
	}
	if ((Share < 0.999f && (IsWaterTerrainType(BaseType) || BaseType == VolcanicLavaTypeId)) ||
		(Share > 0.001f && (IsWaterTerrainType(OverlayType) || OverlayType == VolcanicLavaTypeId)))
	{
		return -1;
	}
	const float ClampedShare = FMath::Clamp(Share, 0.0f, 1.0f);
	const float AshWeight =
		(BaseType == VolcanicAshTypeId ? (1.0f - ClampedShare) : 0.0f) +
		(OverlayType == VolcanicAshTypeId ? ClampedShare : 0.0f);
	const float TransitionWeight =
		(BaseType == VolcanicTransitionTypeId ? (1.0f - ClampedShare) : 0.0f) +
		(OverlayType == VolcanicTransitionTypeId ? ClampedShare : 0.0f);
	const float ObsidianWeight =
		(BaseType == VolcanicObsidianTypeId ? (1.0f - ClampedShare) : 0.0f) +
		(OverlayType == VolcanicObsidianTypeId ? ClampedShare : 0.0f);

	if (AshWeight >= 0.42f)
	{
		// On sloped ash flanks/ridges (>= 10 deg), admit low crust slabs + scoria stones + scree.
		if (NormalZ <= CrustMinSlopeCos && KindRoll < 0.22f)
		{
			return 2; // Crust slab
		}
		if (NormalZ >= ScoriaMaxSlopeCos && KindRoll < 0.60f)
		{
			return 1; // Scoria stone cluster
		}
		return 0; // Scree pebble patch
	}
	// Sparse low scree pebbles on volcanic-envelope transition rock (14) and obsidian ridges (6)
	// so ash borders feather smoothly into surrounding volcanic flanks without touching lava (25).
	if (TransitionWeight >= 0.65f && KindRoll < 0.42f)
	{
		return 0;
	}
	if (ObsidianWeight >= 0.65f)
	{
		if (NormalZ <= CrustMinSlopeCos && KindRoll < 0.14f)
		{
			return 2;
		}
		if (KindRoll < 0.44f)
		{
			return 0;
		}
	}
	return -1;
}

void AcVolcanicAshClutter::LoadPrototypes(TArray<TObjectPtr<UStaticMesh>>& OutMeshes)
{
	static const TCHAR* AssetPaths[MeshCount] = {
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScree0.SM_VolcanicAshScree0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScree1.SM_VolcanicAshScree1"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScoria0.SM_VolcanicAshScoria0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshScoria1.SM_VolcanicAshScoria1"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshCrust0.SM_VolcanicAshCrust0"),
		TEXT("/Game/Mattekar/Rendition/WorldArt/VolcanicAshClutter/SM_VolcanicAshCrust1.SM_VolcanicAshCrust1"),
	};
	OutMeshes.SetNum(MeshCount);
	for (int32 Index = 0; Index < MeshCount; ++Index)
	{
		if (!OutMeshes[Index])
		{
			OutMeshes[Index] = LoadObject<UStaticMesh>(nullptr, AssetPaths[Index]);
		}
	}
}

void AcVolcanicAshClutter::Realize(AActor* Owner, uint32 LandblockWord, int32 LbX, int32 LbY,
	const FAcVolcanicGroundEnvelope& Envelope,
	const AcTerrainMeshRep::FTerrainLandblockGeometry& Geometry,
	const TArray<uint8>& ControlIdx, const TArray<uint8>& ControlWt,
	int32 ControlResolution, int32 BytesPerTexel,
	const TArray<TObjectPtr<UStaticMesh>>& Prototypes, bool bVisible)
{
	if (!Owner || !Owner->GetRootComponent() || ControlResolution <= 0 || BytesPerTexel < 2 ||
		Prototypes.Num() < MeshCount)
	{
		return;
	}
	bool bHasAnyPrototype = false;
	for (int32 Index = 0; Index < MeshCount; ++Index)
	{
		if (Prototypes[Index])
		{
			bHasAnyPrototype = true;
			break;
		}
	}
	if (!bHasAnyPrototype)
	{
		return;
	}

	constexpr int32 CellDim = 8;
	constexpr int32 VertexDim = CellDim + 1;
	if (Geometry.GridPositions.Num() < VertexDim * VertexDim ||
		ControlIdx.Num() < ControlResolution * ControlResolution * BytesPerTexel ||
		ControlWt.Num() < ControlResolution * ControlResolution * BytesPerTexel)
	{
		return;
	}

	const float BlockCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	const float CellMeters = AcUtil::AcLandblockMeters / static_cast<float>(CellDim);
	const float SemiX = FMath::Max(Envelope.RadiusXcm, 1.0f);
	const float SemiY = FMath::Max(Envelope.RadiusYcm, 1.0f);

	TArray<FTransform> Transforms[MeshCount];

	auto TryPlaceCandidate = [&](float NormX, float NormY, uint32 Salt, bool bForceScree) -> int32
	{
		if (NormX <= 0.005f || NormX >= 0.995f || NormY <= 0.005f || NormY >= 0.995f)
		{
			return -1;
		}
		const float KindRoll = HashToUnitFloat(HashClutterSite(LandblockWord, Salt + 2));
		const float DetailRoll = HashToUnitFloat(HashClutterSite(LandblockWord, Salt + 3));

		const int32 Col = FMath::Clamp(FMath::FloorToInt(NormX * static_cast<float>(ControlResolution)), 0, ControlResolution - 1);
		const int32 Row = FMath::Clamp(FMath::FloorToInt(NormY * static_cast<float>(ControlResolution)), 0, ControlResolution - 1);
		const int32 Offset = (Row * ControlResolution + Col) * BytesPerTexel;

		const uint8 BaseType = ControlIdx[Offset];
		const uint8 OverlayType = ControlIdx[Offset + 1];
		const float Share = static_cast<float>(ControlWt[Offset]) / 255.0f;
		const float RoadWeight = static_cast<float>(ControlWt[Offset + 1]) / 255.0f;

		const float LocalXm = NormX * AcUtil::AcLandblockMeters;
		const float LocalYm = NormY * AcUtil::AcLandblockMeters;
		const float WorldXcm = (static_cast<float>(LbX) * AcUtil::AcLandblockMeters + LocalXm) * AcUtil::AcToUe;
		const float WorldYcm = -(static_cast<float>(LbY) * AcUtil::AcLandblockMeters + LocalYm) * AcUtil::AcToUe;

		const float Dx = (WorldXcm - Envelope.CenterXcm) / SemiX;
		const float Dy = (WorldYcm - Envelope.CenterYcm) / SemiY;
		const float EllipseDistSq = Dx * Dx + Dy * Dy;

		const float GridXf = LocalXm / CellMeters;
		const float GridYf = LocalYm / CellMeters;
		const int32 CellX = FMath::Clamp(FMath::FloorToInt(GridXf), 0, CellDim - 1);
		const int32 CellY = FMath::Clamp(FMath::FloorToInt(GridYf), 0, CellDim - 1);
		const float U = FMath::Clamp(GridXf - static_cast<float>(CellX), 0.0f, 1.0f);
		const float V = FMath::Clamp(GridYf - static_cast<float>(CellY), 0.0f, 1.0f);

		const int32 LL = CellX * VertexDim + CellY;
		const int32 LR = (CellX + 1) * VertexDim + CellY;
		const int32 TL = CellX * VertexDim + (CellY + 1);
		const int32 TR = (CellX + 1) * VertexDim + (CellY + 1);

		const bool bSplit = AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY);
		const float LocalZcm = AcTerrainMath::AcTriangleInterpolate(
			bSplit, U, V,
			Geometry.GridPositions[LL].Z, Geometry.GridPositions[LR].Z,
			Geometry.GridPositions[TL].Z, Geometry.GridPositions[TR].Z);

		// Compute exact triangle normal from the active triangle's 3 UE grid positions.
		FVector P0 = FVector::ZeroVector;
		FVector P1 = FVector::ZeroVector;
		FVector P2 = FVector::ZeroVector;
		if (bSplit)
		{
			if (U + V <= 1.0f)
			{
				P0 = Geometry.GridPositions[LL];
				P1 = Geometry.GridPositions[LR];
				P2 = Geometry.GridPositions[TL];
			}
			else
			{
				P0 = Geometry.GridPositions[LR];
				P1 = Geometry.GridPositions[TR];
				P2 = Geometry.GridPositions[TL];
			}
		}
		else
		{
			if (V <= U)
			{
				P0 = Geometry.GridPositions[LL];
				P1 = Geometry.GridPositions[LR];
				P2 = Geometry.GridPositions[TR];
			}
			else
			{
				P0 = Geometry.GridPositions[TL];
				P1 = Geometry.GridPositions[LL];
				P2 = Geometry.GridPositions[TR];
			}
		}
		FVector TriNormal = FVector::CrossProduct(P1 - P0, P2 - P0).GetSafeNormal();
		if (TriNormal.Z < 0.0f)
		{
			TriNormal = -TriNormal;
		}
		if (TriNormal.IsNearlyZero())
		{
			TriNormal = FVector::UpVector;
		}

		int32 Kind = SelectClutterKind(
			BaseType, OverlayType, Share, RoadWeight, TriNormal.Z, EllipseDistSq, KindRoll);
		if (Kind < 0)
		{
			return -1;
		}
		if (bForceScree)
		{
			Kind = 0;
		}
		else if (Kind == 2 && (U < CrustCellEdgeMargin || U > 1.0f - CrustCellEdgeMargin ||
			V < CrustCellEdgeMargin || V > 1.0f - CrustCellEdgeMargin))
		{
			// Avoid placing 1.5 m crust slabs directly across 24 m cell borders where convex ridges crease.
			Kind = 1;
		}

		const int32 Variant = (HashClutterSite(LandblockWord, Salt + 19) & 1u) ? 1 : 0;
		const int32 MeshSlot = Kind * 2 + Variant;
		if (!Prototypes[MeshSlot])
		{
			return -1;
		}

		// Align local Z to exact triangle normal with full 360 deg yaw on every kind so
		// slabs and cobbles never repeat in one direction across a slope like a stamp.
		const float YawRad = DetailRoll * UE_TWO_PI;
		const FVector AnyTangent = FMath::Abs(TriNormal.X) < 0.9f ? FVector::ForwardVector : FVector::RightVector;
		const FVector BaseDir = FVector::CrossProduct(TriNormal, AnyTangent).GetSafeNormal();
		const FVector Forward = BaseDir.RotateAngleAxisRad(YawRad, TriNormal);

		const FQuat Rotation = FRotationMatrix::MakeFromZX(TriNormal, Forward).ToQuat();
		const float ScaleRollX = HashToUnitFloat(HashClutterSite(LandblockWord, Salt + 31));
		const float ScaleRollY = HashToUnitFloat(HashClutterSite(LandblockWord, Salt + 37));
		// Broaden XY footprint with independent X/Y variation to break silhouettes while capping
		// Z <= 1.05x so protrusion stays strictly ankle-high (<= 16 cm) with retail collision authoritative.
		const float ScaleX = Kind == 0
			? FMath::Lerp(1.00f, 1.55f, ScaleRollX)
			: (Kind == 1 ? FMath::Lerp(0.88f, 1.32f, ScaleRollX) : FMath::Lerp(0.85f, 1.48f, ScaleRollX));
		const float ScaleY = Kind == 0
			? FMath::Lerp(1.00f, 1.55f, ScaleRollY)
			: (Kind == 1 ? FMath::Lerp(0.88f, 1.32f, ScaleRollY) : FMath::Lerp(0.80f, 1.48f, ScaleRollY));
		const float ScaleZ = Kind == 0
			? FMath::Lerp(0.85f, 1.05f, ScaleRollX)
			: FMath::Lerp(0.82f, 1.02f, ScaleRollX);
		const float SinkCm = Kind == 2 ? CrustSinkCm : SurfaceSinkCm;

		const FVector LocalPos(
			NormX * BlockCm - TriNormal.X * SinkCm,
			-NormY * BlockCm - TriNormal.Y * SinkCm,
			LocalZcm - TriNormal.Z * SinkCm);

		Transforms[MeshSlot].Emplace(Rotation, LocalPos, FVector(ScaleX, ScaleY, ScaleZ));
		return Kind;
	};

	for (int32 GridY = 0; GridY < GridCellsPerSide; ++GridY)
	{
		for (int32 GridX = 0; GridX < GridCellsPerSide; ++GridX)
		{
			const uint32 CellBaseSalt = static_cast<uint32>(GridY * GridCellsPerSide + GridX) * 24u;
			const float DensityRoll = HashToUnitFloat(HashClutterSite(LandblockWord, CellBaseSalt));
			if (DensityRoll > 0.90f)
			{
				continue;
			}
			const uint32 Salt = CellBaseSalt + 1u;
			const float Jx = HashToUnitFloat(HashClutterSite(LandblockWord, Salt));
			const float Jy = HashToUnitFloat(HashClutterSite(LandblockWord, Salt + 1));
			const float NormX = (static_cast<float>(GridX) + 0.10f + 0.80f * Jx) / static_cast<float>(GridCellsPerSide);
			const float NormY = (static_cast<float>(GridY) + 0.10f + 0.80f * Jy) / static_cast<float>(GridCellsPerSide);

			const int32 PlacedKind = TryPlaceCandidate(NormX, NormY, Salt, false);
			// Cluster 1-2 satellite scree patches around scoria/crust anchors so scatter reads as organic debris fans.
			if (PlacedKind >= 1)
			{
				const float SatAngle0 = HashToUnitFloat(HashClutterSite(LandblockWord, CellBaseSalt + 9u)) * UE_TWO_PI;
				const float SatDistNorm0 = FMath::Lerp(1.4f, 2.7f, HashToUnitFloat(HashClutterSite(LandblockWord, CellBaseSalt + 10u))) / AcUtil::AcLandblockMeters;
				TryPlaceCandidate(
					NormX + FMath::Cos(SatAngle0) * SatDistNorm0,
					NormY + FMath::Sin(SatAngle0) * SatDistNorm0,
					CellBaseSalt + 11u, true);

				if (DensityRoll < 0.52f)
				{
					const float SatAngle1 = SatAngle0 + FMath::Lerp(1.8f, 4.4f, HashToUnitFloat(HashClutterSite(LandblockWord, CellBaseSalt + 16u)));
					const float SatDistNorm1 = FMath::Lerp(2.4f, 4.2f, HashToUnitFloat(HashClutterSite(LandblockWord, CellBaseSalt + 17u))) / AcUtil::AcLandblockMeters;
					TryPlaceCandidate(
						NormX + FMath::Cos(SatAngle1) * SatDistNorm1,
						NormY + FMath::Sin(SatAngle1) * SatDistNorm1,
						CellBaseSalt + 18u, true);
				}
			}
		}
	}

	for (int32 Slot = 0; Slot < MeshCount; ++Slot)
	{
		if (Transforms[Slot].IsEmpty() || !Prototypes[Slot])
		{
			continue;
		}
		UHierarchicalInstancedStaticMeshComponent* Hism =
			NewObject<UHierarchicalInstancedStaticMeshComponent>(Owner);
		if (!Hism)
		{
			continue;
		}
		Hism->ComponentTags.Add(ComponentTag);
		Hism->SetStaticMesh(Prototypes[Slot]);
		Hism->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Hism->SetGenerateOverlapEvents(false);
		Hism->SetCanEverAffectNavigation(false);
		Hism->SetCastShadow(Slot >= 2);
		Hism->SetCullDistances(StartCullDistanceCm, EndCullDistanceCm);
		Hism->SetVisibility(bVisible);
		Hism->SetupAttachment(Owner->GetRootComponent());
		Hism->RegisterComponent();
		Hism->AddInstances(Transforms[Slot], false);
	}
}
