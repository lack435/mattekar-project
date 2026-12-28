// ============================================================================
// Volcanic beautiful-corner runtime: ground-surface material parameters shared by
// every terrain spawn path, the per-landblock thermal-light candidate nomination that
// generated terrain runs on stream-in, and the rendered thermal-light pool with its
// cross-block spacing and hysteresis.
// ============================================================================

#include "AcWorldStreamerVolcanicGround.h"
#include "AcWorldStreamerHelpers.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerTerrainMeshRep.h"
#include "AcBridgeSubsystem.h"
#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
	// Bounded volcanic envelope: the whole volcanic island (IsVolcanicStudyLandblock, 0xB3-0xBF x
	// 0xE8-0xF4) centred on 0xB9EE. The material admits source terrain 6 (obsidian), 25 (cooling
	// lava), 26 (dry ash), 14 (transition rock), and 2 (caldera snow). Water and roads keep
	// their paths. The ellipse core (2150 m radius; island corner 1765 m / 0.82 feather) contains
	// every island block, so the per-block gate is the boundary. UE world Y is inverted from AC
	// landblock Y.
	constexpr float VolcanicGroundCenterXcm = 0xB9 * 19200.0f + 9600.0f;
	constexpr float VolcanicGroundCenterYcm = -(0xEE * 19200.0f + 9600.0f);
	constexpr float VolcanicGroundRadiusXcm = 215000.0f;
	constexpr float VolcanicGroundRadiusYcm = 215000.0f;
	constexpr float VolcanicGroundFeatherFraction = 0.18f;
	// Auto-discovered non-Aerlinthe active volcanic clusters ({25, 26}): full volcanic ground
	// covers every active vertex plus a 24 m transition rim, feathering smoothly over 36 m
	// (so 50% falls ~42 m from the outer active vertex, matching family_v1's 48 m local collar).
	constexpr float VolcanicClusterCoreMarginM = 24.0f;
	constexpr float VolcanicClusterFeatherWidthM = 36.0f;
	constexpr float VolcanicClusterMinFeather = 0.05f;
	constexpr float VolcanicClusterMaxFeather = 0.45f;
	constexpr float VolcanicGroundStrength = 1.0f;
	constexpr float VolcanicLavaEmissionStrength = 2.0f;
	const FLinearColor VolcanicLavaEmissionColor(1.0f, 0.10f, 0.008f, 1.0f);
	const FLinearColor VolcanicLavaCoreEmissionColor(1.0f, 0.32f, 0.025f, 1.0f);
	constexpr float VolcanicHeatShimmerStrength = 0.15f;
	constexpr float VolcanicWallProjectionStrength = 0.86f;
	constexpr float VolcanicSnowHeatTransitionStrength = 0.90f;
	// Caldera snow (source Ice type 2 inside the island): how much of the settled weather cover the
	// authored wind-packed surface scours away on exposed crests, so the rim reads as textured old
	// snow instead of a flat white slab. Drift hollows keep more cover through the macro exposure.
	constexpr float VolcanicCalderaSnowScour = 0.70f;
	// Field-scale read of the same snow from the canonical camera: grey firn patches over tens of
	// metres and an analytic drift-relief normal. The 16 m authored tile alone averages to one tone
	// at 400 to 900 m.
	constexpr float VolcanicCalderaSnowFirn = 1.0f;
	constexpr float VolcanicCalderaSnowDriftRelief = 1.0f;

	// Rendered pool. Only the closest pair pay for local shadows; the remaining lights preserve the
	// broad procedural heat read without turning a whole lava field into shadow-casting point lights.
	constexpr float VolcanicThermalKeyLightIntensityLumens = 65000.0f;
	constexpr float VolcanicThermalFillLightIntensityLumens = 18000.0f;
	constexpr float VolcanicThermalKeyLightRadiusCm = 3200.0f;
	constexpr float VolcanicThermalFillLightRadiusCm = 3800.0f;
	const FLinearColor VolcanicThermalLightColor(1.0f, 0.18f, 0.035f, 1.0f);
	// Nomination spaces candidates 36 m apart only inside a landblock; the density review found
	// cross-block pairs down to 12 m that stacked into one hot spot. The pool re-applies spacing
	// across the whole candidate set when it selects.
	constexpr float VolcanicThermalPoolMinSeparationCm = 3000.0f;
	// Hysteresis: a light already rendered (and already a shadow key) keeps its place unless a
	// challenger is this much closer. Without it, 33 of 122 sampled island poses had the 8th and 9th
	// nearest candidates within 5 m, so a single step swapped a light, and the shadow key jumped
	// between candidates as the player walked.
	constexpr float VolcanicThermalHysteresisRatio = 1.15f;
	constexpr float VolcanicThermalHysteresisCm = 2000.0f;

	// Per-landblock nomination (NominateVolcanicThermalLightCandidates).
	constexpr int32 VolcanicThermalLightCandidatesPerBlock = 4;
	// In-block nomination spacing; the rendered pool applies its own cross-block spacing and
	// hysteresis in RefreshVolcanicThermalLights.
	constexpr float VolcanicThermalLightMinSeparationCm = 3600.0f;
	constexpr float VolcanicThermalLightHeightCm = 120.0f;

}

bool AcWorldStreamerPrivate::IsObsidianRimBlock(uint32 LandblockWord)
{
	// regional_exposures.hlsl dresses every ground type inside this circle (metres east, metres south);
	// everywhere else the plains draw only on their own terrain type.
	constexpr double RimEast = 7520.0;
	constexpr double RimSouth = 11760.0;
	constexpr double RimRadius = 1130.0;
	constexpr double BlockSize = 192.0;
	const double West = ((LandblockWord >> 8) & 0xFFu) * BlockSize;
	const double North = (LandblockWord & 0xFFu) * BlockSize;
	const double East = FMath::Clamp(RimEast, West, West + BlockSize) - RimEast;
	const double South = FMath::Clamp(RimSouth, North, North + BlockSize) - RimSouth;
	return East * East + South * South < RimRadius * RimRadius;
}

bool AcWorldStreamerPrivate::ShowsObsidianGround(uint32 LandblockWord, const TArray<uint8>& TypePlane)
{
	constexpr uint8 ObsidianPlainsType = 6;
	return IsObsidianRimBlock(LandblockWord) || TypePlane.Contains(ObsidianPlainsType);
}

static FAcVolcanicGroundEnvelope MakeStudyIslandEnvelope()
{
	FAcVolcanicGroundEnvelope Envelope;
	Envelope.CenterXcm = VolcanicGroundCenterXcm;
	Envelope.CenterYcm = VolcanicGroundCenterYcm;
	Envelope.RadiusXcm = VolcanicGroundRadiusXcm;
	Envelope.RadiusYcm = VolcanicGroundRadiusYcm;
	Envelope.Feather = VolcanicGroundFeatherFraction;
	Envelope.bCalderaSnowField = true;
	return Envelope;
}

static FAcVolcanicGroundEnvelope FitClusterEnvelope(const TArray<FVector2D>& ActiveVerticesM)
{
	float MinXm = TNumericLimits<float>::Max();
	float MaxXm = TNumericLimits<float>::Lowest();
	float MinYm = TNumericLimits<float>::Max();
	float MaxYm = TNumericLimits<float>::Lowest();
	for (const FVector2D& Vertex : ActiveVerticesM)
	{
		MinXm = FMath::Min(MinXm, static_cast<float>(Vertex.X));
		MaxXm = FMath::Max(MaxXm, static_cast<float>(Vertex.X));
		MinYm = FMath::Min(MinYm, static_cast<float>(Vertex.Y));
		MaxYm = FMath::Max(MaxYm, static_cast<float>(Vertex.Y));
	}
	const float CenterXm = 0.5f * (MinXm + MaxXm);
	const float CenterYm = 0.5f * (MinYm + MaxYm);
	const float HalfXm = FMath::Max(0.5f * (MaxXm - MinXm), 24.0f);
	const float HalfYm = FMath::Max(0.5f * (MaxYm - MinYm), 24.0f);
	float MaxNorm = 0.0f;
	for (const FVector2D& Vertex : ActiveVerticesM)
	{
		const float Dx = (static_cast<float>(Vertex.X) - CenterXm) / HalfXm;
		const float Dy = (static_cast<float>(Vertex.Y) - CenterYm) / HalfYm;
		MaxNorm = FMath::Max(MaxNorm, FMath::Sqrt(Dx * Dx + Dy * Dy));
	}
	const float CoreRadiusXm = HalfXm * MaxNorm + VolcanicClusterCoreMarginM;
	const float CoreRadiusYm = HalfYm * MaxNorm + VolcanicClusterCoreMarginM;
	const float OuterRadiusXm = CoreRadiusXm + VolcanicClusterFeatherWidthM;
	const float OuterRadiusYm = CoreRadiusYm + VolcanicClusterFeatherWidthM;
	const float Feather = FMath::Clamp(
		VolcanicClusterFeatherWidthM / FMath::Max(OuterRadiusXm, OuterRadiusYm),
		VolcanicClusterMinFeather, VolcanicClusterMaxFeather);

	FAcVolcanicGroundEnvelope Envelope;
	Envelope.CenterXcm = CenterXm * 100.0f;
	Envelope.CenterYcm = -CenterYm * 100.0f;
	Envelope.RadiusXcm = OuterRadiusXm * 100.0f;
	Envelope.RadiusYcm = OuterRadiusYm * 100.0f;
	Envelope.Feather = Feather;
	return Envelope;
}

static void CollectEnvelopeLandblocks(
	const FAcVolcanicGroundEnvelope& Envelope, TSet<uint32>& OutWords)
{
	OutWords.Reset();
	const float CenterXm = Envelope.CenterXcm * 0.01f;
	const float CenterYm = -Envelope.CenterYcm * 0.01f;
	const float RadiusXm = FMath::Max(Envelope.RadiusXcm * 0.01f, 1.0f);
	const float RadiusYm = FMath::Max(Envelope.RadiusYcm * 0.01f, 1.0f);
	const int32 MinBx = FMath::Clamp(FMath::FloorToInt((CenterXm - RadiusXm) / AcUtil::AcLandblockMeters), 0, 254);
	const int32 MaxBx = FMath::Clamp(FMath::FloorToInt((CenterXm + RadiusXm) / AcUtil::AcLandblockMeters), 0, 254);
	const int32 MinBy = FMath::Clamp(FMath::FloorToInt((CenterYm - RadiusYm) / AcUtil::AcLandblockMeters), 0, 254);
	const int32 MaxBy = FMath::Clamp(FMath::FloorToInt((CenterYm + RadiusYm) / AcUtil::AcLandblockMeters), 0, 254);
	for (int32 Bx = MinBx; Bx <= MaxBx; ++Bx)
	{
		const float BlockMinX = Bx * AcUtil::AcLandblockMeters;
		const float BlockMaxX = (Bx + 1) * AcUtil::AcLandblockMeters;
		const float ClosestX = FMath::Clamp(CenterXm, BlockMinX, BlockMaxX);
		const float Nx = (ClosestX - CenterXm) / RadiusXm;
		for (int32 By = MinBy; By <= MaxBy; ++By)
		{
			const uint32 Word = (static_cast<uint32>(Bx) << 8) | static_cast<uint32>(By);
			if (AcWorldStreamerPrivate::IsVolcanicStudyLandblock(Word))
			{
				continue;
			}
			const float BlockMinY = By * AcUtil::AcLandblockMeters;
			const float BlockMaxY = (By + 1) * AcUtil::AcLandblockMeters;
			const float ClosestY = FMath::Clamp(CenterYm, BlockMinY, BlockMaxY);
			const float Ny = (ClosestY - CenterYm) / RadiusYm;
			if (Nx * Nx + Ny * Ny <= 1.001f)
			{
				OutWords.Add(Word);
			}
		}
	}
}

void AcWorldStreamerVolcanic::BuildVolcanicGroundEnvelopes(
	const TMap<uint32, FAcLandblockTerrain>& WorldTerrain,
	int32 VertexDim,
	float CellSizeM,
	TMap<uint32, FAcVolcanicGroundEnvelope>& OutEnvelopes)
{
	using AcWorldStreamerPrivate::IsActiveVolcanicTerrainType;
	using AcWorldStreamerPrivate::IsVolcanicStudyLandblock;
	using AcWorldStreamerPrivate::VolcanicStudyMaxX;
	using AcWorldStreamerPrivate::VolcanicStudyMaxY;
	using AcWorldStreamerPrivate::VolcanicStudyMinX;
	using AcWorldStreamerPrivate::VolcanicStudyMinY;

	OutEnvelopes.Reset();
	const FAcVolcanicGroundEnvelope StudyEnvelope = MakeStudyIslandEnvelope();
	for (uint32 X = VolcanicStudyMinX; X <= VolcanicStudyMaxX; ++X)
	{
		for (uint32 Y = VolcanicStudyMinY; Y <= VolcanicStudyMaxY; ++Y)
		{
			const uint32 Word = (X << 8) | Y;
			if (IsVolcanicStudyLandblock(Word))
			{
				OutEnvelopes.Add(Word, StudyEnvelope);
			}
		}
	}
	if (VertexDim <= 1 || CellSizeM <= 0.0f)
	{
		return;
	}

	// Collect all non-Aerlinthe landblocks containing active Lava (25) or DryAsh (26).
	TMap<uint32, TArray<FVector2D>> ActiveVerticesByBlock;
	for (const TPair<uint32, FAcLandblockTerrain>& Pair : WorldTerrain)
	{
		const uint32 Word = Pair.Key;
		if (IsVolcanicStudyLandblock(Word))
		{
			continue;
		}
		const TArray<uint16>& Terrain = Pair.Value.Terrain;
		if (Terrain.Num() < VertexDim * VertexDim)
		{
			continue;
		}
		const int32 LbX = static_cast<int32>((Word >> 8) & 0xFFu);
		const int32 LbY = static_cast<int32>(Word & 0xFFu);
		TArray<FVector2D> BlockVertices;
		for (int32 Vx = 0; Vx < VertexDim; ++Vx)
		{
			for (int32 Vy = 0; Vy < VertexDim; ++Vy)
			{
				const uint8 Type = static_cast<uint8>((Terrain[Vx * VertexDim + Vy] >> 2) & 0x1Fu);
				if (IsActiveVolcanicTerrainType(Type))
				{
					BlockVertices.Emplace(
						LbX * AcUtil::AcLandblockMeters + Vx * CellSizeM,
						LbY * AcUtil::AcLandblockMeters + Vy * CellSizeM);
				}
			}
		}
		if (!BlockVertices.IsEmpty())
		{
			ActiveVerticesByBlock.Add(Word, MoveTemp(BlockVertices));
		}
	}

	// Group active blocks within Chebyshev distance <= 2 into connected clusters.
	struct FVolcanicCluster
	{
		TArray<FVector2D> VerticesM;
		FAcVolcanicGroundEnvelope Envelope;
		TSet<uint32> AdmittedWords;
	};
	TArray<FVolcanicCluster> Clusters;
	TSet<uint32> Visited;
	for (const TPair<uint32, TArray<FVector2D>>& Pair : ActiveVerticesByBlock)
	{
		if (Visited.Contains(Pair.Key))
		{
			continue;
		}
		FVolcanicCluster& Cluster = Clusters.AddDefaulted_GetRef();
		TArray<uint32> Queue;
		Queue.Add(Pair.Key);
		Visited.Add(Pair.Key);
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const uint32 Current = Queue[Head];
			if (const TArray<FVector2D>* Verts = ActiveVerticesByBlock.Find(Current))
			{
				Cluster.VerticesM.Append(*Verts);
			}
			const int32 Cx = static_cast<int32>((Current >> 8) & 0xFFu);
			const int32 Cy = static_cast<int32>(Current & 0xFFu);
			for (int32 Dx = -2; Dx <= 2; ++Dx)
			{
				const int32 Nx = Cx + Dx;
				if (Nx < 0 || Nx > 254) { continue; }
				for (int32 Dy = -2; Dy <= 2; ++Dy)
				{
					const int32 Ny = Cy + Dy;
					if (Ny < 0 || Ny > 254) { continue; }
					const uint32 Neighbor = (static_cast<uint32>(Nx) << 8) | static_cast<uint32>(Ny);
					if (ActiveVerticesByBlock.Contains(Neighbor) && !Visited.Contains(Neighbor))
					{
						Visited.Add(Neighbor);
						Queue.Add(Neighbor);
					}
				}
			}
		}
		Cluster.Envelope = FitClusterEnvelope(Cluster.VerticesM);
		CollectEnvelopeLandblocks(Cluster.Envelope, Cluster.AdmittedWords);
	}

	// Merge any clusters whose fitted ellipses touch a common landblock so no two clusters
	// ever compete for one landblock's MID or introduce a UV seam across a shared edge.
	bool bMerged = true;
	while (bMerged)
	{
		bMerged = false;
		for (int32 A = 0; A < Clusters.Num() && !bMerged; ++A)
		{
			for (int32 B = A + 1; B < Clusters.Num() && !bMerged; ++B)
			{
				bool bOverlap = false;
				for (const uint32 Word : Clusters[B].AdmittedWords)
				{
					if (Clusters[A].AdmittedWords.Contains(Word))
					{
						bOverlap = true;
						break;
					}
				}
				if (bOverlap)
				{
					Clusters[A].VerticesM.Append(Clusters[B].VerticesM);
					Clusters[A].Envelope = FitClusterEnvelope(Clusters[A].VerticesM);
					CollectEnvelopeLandblocks(Clusters[A].Envelope, Clusters[A].AdmittedWords);
					Clusters.RemoveAtSwap(B);
					bMerged = true;
				}
			}
		}
	}

	for (const FVolcanicCluster& Cluster : Clusters)
	{
		for (const uint32 Word : Cluster.AdmittedWords)
		{
			OutEnvelopes.Add(Word, Cluster.Envelope);
		}
	}
}

void AcWorldStreamerVolcanic::ApplyVolcanicGroundParameters(
	UMaterialInstanceDynamic* MID, const FAcVolcanicGroundEnvelope* Envelope, bool bRemasteredWorldArt)
{
	if (!MID)
	{
		return;
	}
	MID->SetScalarParameterValue(TEXT("VolcanicGroundStrength"),
		bRemasteredWorldArt && Envelope ? VolcanicGroundStrength : 0.0f);
	if (Envelope)
	{
		MID->SetVectorParameterValue(TEXT("VolcanicGroundMaskCenterCm"), FLinearColor(
			Envelope->CenterXcm, Envelope->CenterYcm, 0.0f, 0.0f));
		MID->SetVectorParameterValue(TEXT("VolcanicGroundMaskRadiiCm"), FLinearColor(
			Envelope->RadiusXcm, Envelope->RadiusYcm, 0.0f, 0.0f));
		MID->SetScalarParameterValue(TEXT("VolcanicGroundMaskFeather"), Envelope->Feather);
	}
	else
	{
		MID->SetVectorParameterValue(TEXT("VolcanicGroundMaskCenterCm"), FLinearColor(
			VolcanicGroundCenterXcm, VolcanicGroundCenterYcm, 0.0f, 0.0f));
		MID->SetVectorParameterValue(TEXT("VolcanicGroundMaskRadiiCm"), FLinearColor(
			VolcanicGroundRadiusXcm, VolcanicGroundRadiusYcm, 0.0f, 0.0f));
		MID->SetScalarParameterValue(TEXT("VolcanicGroundMaskFeather"), VolcanicGroundFeatherFraction);
	}
	MID->SetScalarParameterValue(TEXT("VolcanicLavaEmissionStrength"), VolcanicLavaEmissionStrength);
	MID->SetVectorParameterValue(TEXT("VolcanicLavaEmissionColor"), VolcanicLavaEmissionColor);
	MID->SetVectorParameterValue(TEXT("VolcanicLavaCoreEmissionColor"), VolcanicLavaCoreEmissionColor);
	MID->SetScalarParameterValue(TEXT("VolcanicHeatShimmerStrength"), VolcanicHeatShimmerStrength);
	MID->SetScalarParameterValue(TEXT("VolcanicWallProjectionStrength"), VolcanicWallProjectionStrength);
	MID->SetScalarParameterValue(
		TEXT("VolcanicSnowHeatTransitionStrength"), VolcanicSnowHeatTransitionStrength);
	MID->SetScalarParameterValue(TEXT("VolcanicCalderaSnowScour"), VolcanicCalderaSnowScour);
	// No envelope is the island's own default; a cluster's snow keeps the authored tile alone.
	const bool bCalderaSnowField = !Envelope || Envelope->bCalderaSnowField;
	MID->SetScalarParameterValue(TEXT("VolcanicCalderaSnowFirn"),
		bCalderaSnowField ? VolcanicCalderaSnowFirn : 0.0f);
	MID->SetScalarParameterValue(TEXT("VolcanicCalderaSnowDriftRelief"),
		bCalderaSnowField ? VolcanicCalderaSnowDriftRelief : 0.0f);
}

void UAcWorldStreamer::DumpVolcanicThermalLights() const
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (World == nullptr)
	{
		UE_LOG(LogAcWorldStream, Warning, TEXT("volcanic thermal dump: no world"));
		return;
	}
	FVector CameraUe = FVector::ZeroVector;
	bool bHaveCamera = false;
	if (const APlayerController* PC = World->GetFirstPlayerController())
	{
		if (PC->PlayerCameraManager)
		{
			CameraUe = PC->PlayerCameraManager->GetCameraLocation();
			bHaveCamera = true;
		}
	}
	// Per-landblock nomination counts, then every candidate with its camera distance.
	TMap<uint32, int32> PerBlock;
	for (const TPair<uint64, FVector>& Pair : State().VolcanicThermalLightCandidatesAc)
	{
		PerBlock.FindOrAdd(static_cast<uint32>(Pair.Key >> 8))++;
	}
	PerBlock.KeySort(TLess<uint32>());
	UE_LOG(LogAcWorldStream, Display, TEXT("volcanic thermal dump: %d candidates across %d landblocks"),
		State().VolcanicThermalLightCandidatesAc.Num(), PerBlock.Num());
	for (const TPair<uint32, int32>& Pair : PerBlock)
	{
		UE_LOG(LogAcWorldStream, Display, TEXT("volcanic thermal block 0x%04X candidates=%d"),
			Pair.Key, Pair.Value);
	}
	for (const TPair<uint64, FVector>& Pair : State().VolcanicThermalLightCandidatesAc)
	{
		const FVector Ue = AcUtil::AcWorldToUe(Pair.Value, World);
		const float DistM = bHaveCamera ? FVector::Dist(Ue, CameraUe) / AcUtil::AcToUe : -1.0f;
		UE_LOG(LogAcWorldStream, Display,
			TEXT("volcanic thermal candidate 0x%04X#%d ac=(%.1f,%.1f,%.1f) camera_m=%.1f"),
			static_cast<uint32>(Pair.Key >> 8), static_cast<int32>(Pair.Key & 0xFF),
			Pair.Value.X, Pair.Value.Y, Pair.Value.Z, DistM);
	}
	// The live pool: which slots render, where, whether they cast shadows, and how far apart they are.
	TArray<FVector> Visible;
	for (int32 Index = 0; Index < VolcanicThermalLightPool.Num(); ++Index)
	{
		const UPointLightComponent* Light = VolcanicThermalLightPool[Index];
		if (!IsValid(Light)) { continue; }
		const FVector Loc = Light->GetComponentLocation();
		const bool bVisible = Light->GetVisibleFlag();
		if (bVisible) { Visible.Add(Loc); }
		const uint64 Key = Index < State().VolcanicThermalPoolKeys.Num() ? State().VolcanicThermalPoolKeys[Index] : 0;
		UE_LOG(LogAcWorldStream, Display,
			TEXT("volcanic thermal pool[%d] visible=%d shadow=%d key=0x%04X#%d lumens=%.0f radius_m=%.1f camera_m=%.1f"),
			Index, bVisible ? 1 : 0, Light->CastShadows ? 1 : 0,
			static_cast<uint32>(Key >> 8), static_cast<int32>(Key & 0xFF), Light->Intensity,
			Light->AttenuationRadius / AcUtil::AcToUe,
			bHaveCamera ? FVector::Dist(Loc, CameraUe) / AcUtil::AcToUe : -1.0f);
	}
	float MinSepM = TNumericLimits<float>::Max();
	for (int32 A = 0; A < Visible.Num(); ++A)
	{
		for (int32 B = A + 1; B < Visible.Num(); ++B)
		{
			MinSepM = FMath::Min(MinSepM, static_cast<float>(FVector::Dist(Visible[A], Visible[B])) / AcUtil::AcToUe);
		}
	}
	UE_LOG(LogAcWorldStream, Display, TEXT("volcanic thermal pool: %d visible, min separation %.1f m"),
		Visible.Num(), Visible.Num() > 1 ? MinSepM : 0.0f);
}

void UAcWorldStreamer::RemoveVolcanicThermalLightCandidates(uint32 LandblockWord)
{
	for (auto It = State().VolcanicThermalLightCandidatesAc.CreateIterator(); It; ++It)
	{
		if (static_cast<uint32>(It.Key() >> 8) == LandblockWord)
		{
			It.RemoveCurrent();
			++State().VolcanicThermalCandidateRevision;
		}
	}
}

void UAcWorldStreamer::NominateVolcanicThermalLightCandidates(uint32 LandblockWord, int32 LbX, int32 LbY,
	const AcTerrainMeshRep::FTerrainLandblockGeometry& Geometry, const TArray<uint8>& ThermalIdx,
	const TArray<uint8>& ThermalWt, int32 ThermalControlRes)
{
	using AcUtil::AcLandblockMeters;
	using AcUtil::AcToUe;
	using AcWorldStreamerPrivate::IsVolcanicThermalCandidateEligible;
	using AcWorldStreamerPrivate::VolcanicThermalLavaCoverage;
	// The full heightmesh grid, not the rendered mesh: the nomination samples heights and normals
	// by grid vertex whether or not the block renders clipped.
	const int32 VD = State().WorldVertexDim, CD = VD - 1;
	const TArray<FVector>& Pos = Geometry.GridPositions;
	const TArray<FVector>& Nrm = Geometry.GridNormals;
	// A location-agnostic hot-patch recipe, admitted on Aerlinthe and every discovered active
	// volcanic cluster. The control scan produces stable AC-world candidates;
	// RefreshVolcanicThermalLights selects only the nearest small pool, so world-wide type-25
	// coverage does not scale rendered lights with the 15x15 terrain window.
	RemoveVolcanicThermalLightCandidates(LandblockWord);
	if (FindVolcanicGroundEnvelope(LandblockWord) && ThermalControlRes > 0 &&
		BakedTerrain->GetControlBytesPerTexel() >= 2 &&
		ThermalIdx.Num() >= ThermalControlRes * ThermalControlRes * BakedTerrain->GetControlBytesPerTexel() &&
		ThermalWt.Num() >= ThermalControlRes * ThermalControlRes * BakedTerrain->GetControlBytesPerTexel())
	{
		struct FThermalCandidate
		{
			FVector AcWorldM = FVector::ZeroVector;
			float Score = 0.0f;
		};
		TArray<FThermalCandidate> Candidates;
		const int32 Step = FMath::Max(1, ThermalControlRes / 32);
		for (int32 Row = Step / 2; Row < ThermalControlRes; Row += Step)
		{
			for (int32 Col = Step / 2; Col < ThermalControlRes; Col += Step)
			{
				const int32 Offset = (Row * ThermalControlRes + Col) * BakedTerrain->GetControlBytesPerTexel();
				const uint8 BaseType = ThermalIdx[Offset];
				const uint8 OverlayType = ThermalIdx[Offset + 1];
				const float Share = static_cast<float>(ThermalWt[Offset]) / 255.0f;
				const float Road = static_cast<float>(ThermalWt[Offset + 1]) / 255.0f;
				const float LocalXm = (static_cast<float>(Col) + 0.5f) /
					static_cast<float>(ThermalControlRes) * AcLandblockMeters;
				const float LocalYm = (static_cast<float>(Row) + 0.5f) /
					static_cast<float>(ThermalControlRes) * AcLandblockMeters;
				const float GridX = LocalXm / State().WorldCellSizeM;
				const float GridY = LocalYm / State().WorldCellSizeM;
				const int32 CellX = FMath::Clamp(FMath::FloorToInt(GridX), 0, CD - 1);
				const int32 CellY = FMath::Clamp(FMath::FloorToInt(GridY), 0, CD - 1);
				const int32 NormalX = FMath::Clamp(FMath::RoundToInt(GridX), 0, CD);
				const int32 NormalY = FMath::Clamp(FMath::RoundToInt(GridY), 0, CD);
				const float NormalZ = Nrm[NormalX * VD + NormalY].Z;
				if (!IsVolcanicThermalCandidateEligible(
					BaseType, OverlayType, Share, Road, NormalZ))
				{
					continue;
				}
				const float LavaCoverage =
					VolcanicThermalLavaCoverage(BaseType, OverlayType, Share);
				const float U = GridX - CellX;
				const float V = GridY - CellY;
				const int32 LL = CellX * VD + CellY;
				const int32 LR = (CellX + 1) * VD + CellY;
				const int32 TL = CellX * VD + CellY + 1;
				const int32 TR = (CellX + 1) * VD + CellY + 1;
				const float HeightCm = AcTerrainMath::AcTriangleInterpolate(
					AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY), U, V,
					Pos[LL].Z, Pos[LR].Z, Pos[TL].Z, Pos[TR].Z);
				uint32 Hash = LandblockWord * 0x9E3779B9u ^
					static_cast<uint32>(Row * ThermalControlRes + Col) * 0x85EBCA6Bu;
				Hash ^= Hash >> 16;
				Hash *= 0x7FEB352Du;
				Hash ^= Hash >> 15;
				const float StableTieBreak = static_cast<float>(Hash & 0xFFFFu) / 65535.0f;
				FThermalCandidate& Candidate = Candidates.AddDefaulted_GetRef();
				Candidate.AcWorldM = FVector(
					LbX * AcLandblockMeters + LocalXm,
					LbY * AcLandblockMeters + LocalYm,
					HeightCm / AcToUe + VolcanicThermalLightHeightCm / AcToUe);
				Candidate.Score = LavaCoverage * 2.0f + StableTieBreak;
			}
		}
		Candidates.Sort([](const FThermalCandidate& A, const FThermalCandidate& B)
		{
			return A.Score > B.Score;
		});
		TArray<FVector> Selected;
		const float MinSeparationM = VolcanicThermalLightMinSeparationCm / AcToUe;
		for (const FThermalCandidate& Candidate : Candidates)
		{
			bool bSeparated = true;
			for (const FVector& Existing : Selected)
			{
				if (FVector::DistSquared2D(Existing, Candidate.AcWorldM) <
					FMath::Square(MinSeparationM))
				{
					bSeparated = false;
					break;
				}
			}
			if (!bSeparated) { continue; }
			const uint64 Key = (static_cast<uint64>(LandblockWord) << 8) |
				static_cast<uint64>(Selected.Num());
			State().VolcanicThermalLightCandidatesAc.Add(Key, Candidate.AcWorldM);
			++State().VolcanicThermalCandidateRevision;
			Selected.Add(Candidate.AcWorldM);
			if (Selected.Num() >= VolcanicThermalLightCandidatesPerBlock) { break; }
		}
		if (Selected.Num() > 0)
		{
			UE_LOG(LogAcWorldStream, Verbose,
				TEXT("volcanic thermal candidates 0x%04X -> %d"), LandblockWord, Selected.Num());
		}
	}
}

TArray<int32> AcWorldStreamerPrivate::AssignVolcanicThermalSlots(
	TConstArrayView<uint64> PreviousKeys, TConstArrayView<uint64> ChosenKeys)
{
	TArray<int32> Slots;
	Slots.Init(INDEX_NONE, ChosenKeys.Num());
	TArray<int32> Unplaced;
	for (int32 Chosen = 0; Chosen < ChosenKeys.Num(); ++Chosen)
	{
		const int32 Previous = PreviousKeys.IndexOfByKey(ChosenKeys[Chosen]);
		if (Slots.IsValidIndex(Previous) &&
			IsVolcanicThermalShadowKey(Previous) == IsVolcanicThermalShadowKey(Chosen))
		{
			Slots[Previous] = Chosen;
		}
		else
		{
			Unplaced.Add(Chosen);
		}
	}
	// Both lists run in tier order and each tier has as many free slots as unplaced candidates.
	int32 NextUnplaced = 0;
	for (int32& Slot : Slots)
	{
		if (Slot == INDEX_NONE)
		{
			Slot = Unplaced[NextUnplaced++];
		}
	}
	return Slots;
}

void UAcWorldStreamer::RefreshVolcanicThermalLights(
	const FVector& PlayerUeLocation, bool bHavePlayerPose)
{
	using AcWorldStreamerPrivate::ClampVolcanicThermalVisibleCount;
	using AcWorldStreamerPrivate::IsVolcanicThermalShadowKey;
	using AcWorldStreamerPrivate::VolcanicThermalLightVisibleBudget;
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	const bool bEnabled = World != nullptr && bHavePlayerPose && Assets != nullptr &&
		Assets->GetRequestedWorldArtTerrainRendition() == 2;
	// The pool is a pure function of the candidate set, the player's pose and the enable state
	// (plus its own hysteresis memory, which only a refresh moves). While those repeat, the ranking,
	// the greedy selection and the per-light writes would reproduce the pool as it stands. The
	// owner must still be alive whenever candidates exist, or the refresh must run to recreate it.
	if (State().bLastThermalRefreshValid && bEnabled == State().bLastThermalRefreshEnabled &&
		State().LastThermalRefreshCandidateRevision == State().VolcanicThermalCandidateRevision &&
		(!bEnabled || (PlayerUeLocation == State().LastThermalRefreshPlayerUe &&
			(State().VolcanicThermalLightCandidatesAc.IsEmpty() || IsValid(VolcanicThermalLightOwner)))))
	{
		return;
	}
	State().bLastThermalRefreshValid = true;
	State().bLastThermalRefreshEnabled = bEnabled;
	State().LastThermalRefreshCandidateRevision = State().VolcanicThermalCandidateRevision;
	State().LastThermalRefreshPlayerUe = PlayerUeLocation;
	struct FVisibleCandidate
	{
		uint64 Key = 0;
		FVector WorldLocation = FVector::ZeroVector;
		float Distance = 0.0f;
		// Ranking distance: members of the current pool (and current shadow keys) rank with a bonus,
		// so a challenger must beat them by the hysteresis margin to displace them or take their tier.
		float RankDistance = 0.0f;
	};
	TArray<FVisibleCandidate> Ranked;
	if (bEnabled)
	{
		const int32 PreviousKeyCount = FMath::Min(
			State().VolcanicThermalPoolKeys.Num(), AcWorldStreamerPrivate::VolcanicThermalLightShadowBudget);
		Ranked.Reserve(State().VolcanicThermalLightCandidatesAc.Num());
		for (const TPair<uint64, FVector>& Pair : State().VolcanicThermalLightCandidatesAc)
		{
			FVisibleCandidate& Candidate = Ranked.AddDefaulted_GetRef();
			Candidate.Key = Pair.Key;
			Candidate.WorldLocation = AcUtil::AcWorldToUe(Pair.Value, World);
			Candidate.Distance = FVector::Dist(Candidate.WorldLocation, PlayerUeLocation);
			const int32 PreviousSlot = State().VolcanicThermalPoolKeys.IndexOfByKey(Pair.Key);
			// One bonus for membership, a second for holding a shadow-key slot, so the key tier is
			// as sticky against the fills as the pool is against the outside.
			float Bonus = PreviousSlot != INDEX_NONE ? 1.0f : 0.0f;
			if (PreviousSlot != INDEX_NONE && PreviousSlot < PreviousKeyCount) { Bonus += 1.0f; }
			Candidate.RankDistance = Candidate.Distance;
			for (int32 Step = 0; Step < static_cast<int32>(Bonus); ++Step)
			{
				Candidate.RankDistance =
					Candidate.RankDistance / VolcanicThermalHysteresisRatio - VolcanicThermalHysteresisCm;
			}
		}
		Ranked.Sort([](const FVisibleCandidate& A, const FVisibleCandidate& B)
		{
			return A.RankDistance < B.RankDistance;
		});
	}

	// Greedy nearest-first selection with cross-block spacing: a candidate within the pool
	// separation of an already selected light is skipped, whichever landblock nominated it.
	TArray<FVisibleCandidate> Nearest;
	const int32 Budget = ClampVolcanicThermalVisibleCount(Ranked.Num());
	for (const FVisibleCandidate& Candidate : Ranked)
	{
		if (Nearest.Num() >= Budget) { break; }
		bool bSeparated = true;
		for (const FVisibleCandidate& Chosen : Nearest)
		{
			if (FVector::DistSquared2D(Chosen.WorldLocation, Candidate.WorldLocation) <
				FMath::Square(VolcanicThermalPoolMinSeparationCm))
			{
				bSeparated = false;
				break;
			}
		}
		if (bSeparated) { Nearest.Add(Candidate); }
	}

	if (Nearest.Num() > 0 && !IsValid(VolcanicThermalLightOwner))
	{
		VolcanicThermalLightPool.Reset();
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		VolcanicThermalLightOwner = World->SpawnActor<AActor>(
			AActor::StaticClass(), FTransform::Identity, Params);
	}
	while (IsValid(VolcanicThermalLightOwner) &&
		VolcanicThermalLightPool.Num() < VolcanicThermalLightVisibleBudget)
	{
		UPointLightComponent* Light = NewObject<UPointLightComponent>(VolcanicThermalLightOwner);
		if (Light == nullptr) { break; }
		const bool bShadowKey = IsVolcanicThermalShadowKey(VolcanicThermalLightPool.Num());
		VolcanicThermalLightOwner->AddInstanceComponent(Light);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Lumens);
		Light->SetUseInverseSquaredFalloff(true);
		Light->SetIntensity(bShadowKey
			? VolcanicThermalKeyLightIntensityLumens
			: VolcanicThermalFillLightIntensityLumens);
		Light->SetAttenuationRadius(bShadowKey
			? VolcanicThermalKeyLightRadiusCm
			: VolcanicThermalFillLightRadiusCm);
		Light->SetSourceRadius(bShadowKey ? 120.0f : 280.0f);
		Light->SetLightColor(VolcanicThermalLightColor);
		Light->SetCastShadows(bShadowKey);
		Light->SetCastVolumetricShadow(false);
		Light->SetVolumetricScatteringIntensity(0.35f);
		Light->SetVisibility(false);
		Light->RegisterComponent();
		VolcanicThermalLightPool.Add(Light);
	}
	TArray<uint64> ChosenKeys;
	ChosenKeys.Reserve(Nearest.Num());
	for (const FVisibleCandidate& Chosen : Nearest)
	{
		ChosenKeys.Add(Chosen.Key);
	}
	const TArray<int32> Slots =
		AcWorldStreamerPrivate::AssignVolcanicThermalSlots(State().VolcanicThermalPoolKeys, ChosenKeys);
	State().VolcanicThermalPoolKeys.Reset();
	for (int32 Index = 0; Index < VolcanicThermalLightPool.Num(); ++Index)
	{
		UPointLightComponent* Light = VolcanicThermalLightPool[Index];
		if (!IsValid(Light)) { continue; }
		const bool bVisible = Index < Slots.Num();
		if (bVisible)
		{
			const FVisibleCandidate& Shown = Nearest[Slots[Index]];
			Light->SetWorldLocation(Shown.WorldLocation);
			State().VolcanicThermalPoolKeys.Add(Shown.Key);
		}
		Light->SetVisibility(bVisible);
	}
}
