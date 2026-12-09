// ============================================================================
// Streamed surface response: padded snow control planes, the snow climate/coverage
// gate atlas, per-texel environment surface sampling, and terrain snow shells.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcBakedTerrainReader.h"
#include "AcAssetLibrary.h"
#include "AcWorldStreamerSurfaceUtilities.h"
#include "Util/AcFrameMath.h"
#include "Util/AcSurfaceMath.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshResources.h"

#include "AcBridgeLog.h"

namespace
{
	constexpr int32 SnowShellSubdivisions = 16;
}

bool UAcWorldStreamer::BuildPaddedSnowControlPlanes(uint32 Word, TArray<uint8>& IdxPlane,
	TArray<uint8>& WtPlane)
{
	const int32 LbX = static_cast<int32>((Word >> 8) & 0xff);
	const int32 LbY = static_cast<int32>(Word & 0xff);
	// Resolve the complete 3x3 source set before retaining any TMap pointer: a cache insertion can
	// rehash the map. Negative entries remain useful and fall back to the center edge below.
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			if (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
			{
				ResolveEnvironmentSurfaceSemanticTile(
					(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY));
			}
		}
	}
	const FAcEnvironmentSurfaceSemanticTile* Center = EnvironmentSurfaceSemanticTiles.Find(Word);
	if (!Center || !Center->bValid) { return false; }

	const int32 N = BakedTerrain->GetControlResolution();
	const int32 Bpt = BakedTerrain->GetControlBytesPerTexel();
	const int32 M = N + 2;
	IdxPlane.SetNumUninitialized(M * M * Bpt);
	WtPlane.SetNumUninitialized(M * M * Bpt);
	auto CopyTexel = [&](TArray<uint8>& Dst, const TArray<uint8>& Src,
		int32 Dx, int32 Dy, int32 Sx, int32 Sy)
	{
		FMemory::Memcpy(Dst.GetData() + (static_cast<int64>(Dy) * M + Dx) * Bpt,
			Src.GetData() + (static_cast<int64>(Sy) * N + Sx) * Bpt, Bpt);
	};
	for (int32 Row = 0; Row < N; ++Row)
	{
		FMemory::Memcpy(IdxPlane.GetData() + (static_cast<int64>(Row + 1) * M + 1) * Bpt,
			Center->IndexPlane.GetData() + static_cast<int64>(Row) * N * Bpt,
			static_cast<int64>(N) * Bpt);
		FMemory::Memcpy(WtPlane.GetData() + (static_cast<int64>(Row + 1) * M + 1) * Bpt,
			Center->WeightPlane.GetData() + static_cast<int64>(Row) * N * Bpt,
			static_cast<int64>(N) * Bpt);
	}
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			if (Dx == 0 && Dy == 0) { continue; }
			const int32 NbX = LbX + Dx;
			const int32 NbY = LbY + Dy;
			const uint32 NbWord = (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
				? (static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY) : MAX_uint32;
			const FAcEnvironmentSurfaceSemanticTile* Neighbor = NbWord != MAX_uint32
				? EnvironmentSurfaceSemanticTiles.Find(NbWord) : nullptr;
			const bool bHaveNeighbor = Neighbor && Neighbor->bValid;
			const FAcEnvironmentSurfaceSemanticTile* SourceTile = bHaveNeighbor ? Neighbor : Center;
			const int32 DstX = Dx < 0 ? 0 : (Dx > 0 ? M - 1 : 1);
			const int32 DstY = Dy < 0 ? 0 : (Dy > 0 ? M - 1 : 1);
			const int32 SrcX = bHaveNeighbor ? (Dx < 0 ? N - 1 : 0) : (Dx < 0 ? 0 : N - 1);
			const int32 SrcY = bHaveNeighbor ? (Dy < 0 ? N - 1 : 0) : (Dy < 0 ? 0 : N - 1);
			if (Dx != 0 && Dy != 0)
			{
				CopyTexel(IdxPlane, SourceTile->IndexPlane, DstX, DstY, SrcX, SrcY);
				CopyTexel(WtPlane, SourceTile->WeightPlane, DstX, DstY, SrcX, SrcY);
			}
			else if (Dy == 0)
			{
				for (int32 Row = 0; Row < N; ++Row)
				{
					CopyTexel(IdxPlane, SourceTile->IndexPlane, DstX, Row + 1, SrcX, Row);
					CopyTexel(WtPlane, SourceTile->WeightPlane, DstX, Row + 1, SrcX, Row);
				}
			}
			else
			{
				for (int32 Col = 0; Col < N; ++Col)
				{
					CopyTexel(IdxPlane, SourceTile->IndexPlane, Col + 1, DstY, Col, SrcY);
					CopyTexel(WtPlane, SourceTile->WeightPlane, Col + 1, DstY, Col, SrcY);
				}
			}
		}
	}
	return true;
}

float UAcWorldStreamer::SampleBlurredSnowControlWeight(uint32 Word, float SourceX,
	float SourceY, int32 Channel)
{
	const int32 N = BakedTerrain->GetControlResolution();
	const int32 Bpt = BakedTerrain->GetControlBytesPerTexel();
	const int32 LbX = static_cast<int32>((Word >> 8) & 0xff);
	const int32 LbY = static_cast<int32>(Word & 0xff);
	auto SampleByte = [&](int32 X, int32 Y)
	{
		int32 Dx = X < 0 ? -1 : (X >= N ? 1 : 0);
		int32 Dy = Y < 0 ? -1 : (Y >= N ? 1 : 0);
		int32 LocalX = X < 0 ? X + N : (X >= N ? X - N : X);
		int32 LocalY = Y < 0 ? Y + N : (Y >= N ? Y - N : Y);
		const int32 NbX = LbX + Dx;
		const int32 NbY = LbY + Dy;
		const FAcEnvironmentSurfaceSemanticTile* Tile = nullptr;
		if (NbX >= 0 && NbX <= 255 && NbY >= 0 && NbY <= 255)
		{
			Tile = ResolveEnvironmentSurfaceSemanticTile(
				(static_cast<uint32>(NbX) << 8) | static_cast<uint32>(NbY));
		}
		if (!Tile || !Tile->bValid)
		{
			Tile = ResolveEnvironmentSurfaceSemanticTile(Word);
			LocalX = FMath::Clamp(X, 0, N - 1);
			LocalY = FMath::Clamp(Y, 0, N - 1);
		}
		if (!Tile || !Tile->bValid) { return 0.0f; }
		const int64 Index = (static_cast<int64>(LocalY) * N + LocalX) * Bpt + Channel;
		return Tile->WeightPlane.IsValidIndex(Index)
			? static_cast<float>(Tile->WeightPlane[Index]) / 255.0f : 0.0f;
	};
	auto Bilinear = [&](float X, float Y)
	{
		const int32 X0 = FMath::FloorToInt(X);
		const int32 Y0 = FMath::FloorToInt(Y);
		return AcSurfaceMath::BilinearControlWeight(
			SampleByte(X0, Y0), SampleByte(X0 + 1, Y0),
			SampleByte(X0, Y0 + 1), SampleByte(X0 + 1, Y0 + 1),
			X - static_cast<float>(X0), Y - static_cast<float>(Y0));
	};
	return 0.25f * (
		Bilinear(SourceX - 0.5f, SourceY - 0.5f) +
		Bilinear(SourceX + 0.5f, SourceY - 0.5f) +
		Bilinear(SourceX - 0.5f, SourceY + 0.5f) +
		Bilinear(SourceX + 0.5f, SourceY + 0.5f));
}

bool UAcWorldStreamer::BuildSnowGate(uint32 CenterWord, int32 Radius, int32 TexelsPerBlock,
	float ClimateOverride, TArray<uint8>& OutGate)
{
	return BuildSnowGateInternal(CenterWord, Radius, TexelsPerBlock, true, ClimateOverride, OutGate);
}

bool UAcWorldStreamer::HasSnowGateLandblock(uint32 LandblockWord) const
{
	return BakedTerrain->HasControlRecord(LandblockWord);
}

bool UAcWorldStreamer::BuildSnowClimateGate(uint32 CenterWord, int32 Radius,
	int32 TexelsPerBlock, float ClimateOverride, TArray<uint8>& OutGate)
{
	return BuildSnowGateInternal(CenterWord, Radius, TexelsPerBlock, false, ClimateOverride, OutGate);
}

bool UAcWorldStreamer::BuildSnowGateInternal(uint32 CenterWord, int32 Radius,
	int32 TexelsPerBlock, bool bApplyCoverage, float ClimateOverride, TArray<uint8>& OutGate)
{
	if (!Assets || !BakedTerrain->IsCoverageWorldValid() || BakedTerrain->GetControlResolution() <= 0 || Radius < 0 || TexelsPerBlock <= 0)
	{
		OutGate.Reset();
		return false;
	}
	const int32 Blocks = Radius * 2 + 1;
	const int32 AtlasRes = Blocks * TexelsPerBlock;
	OutGate.Init(0, AtlasRes * AtlasRes);
	const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xff);
	const int32 CenterY = static_cast<int32>(CenterWord & 0xff);
	TArray<uint8> PaddedIdx;
	TArray<uint8> PaddedWt;
	TArray<uint8> Coverage;
	bool bAnyControl = false;
	// Terrain identities are bytes. Resolve the small climate table once per build instead of
	// performing two TMap lookups for every output texel; do not retain it across rendition changes.
	bool IsSnow[256];
	for (int32 Type = 0; Type < UE_ARRAY_COUNT(IsSnow); ++Type)
	{
		IsSnow[Type] = Assets->FindTerrainClimate(static_cast<uint8>(Type)) == EAcTerrainClimate::Snow;
	}
	for (int32 BlockY = 0; BlockY < Blocks; ++BlockY)
	{
		for (int32 BlockX = 0; BlockX < Blocks; ++BlockX)
		{
			const int32 LbX = CenterX - Radius + BlockX;
			const int32 LbY = CenterY - Radius + BlockY;
			if (LbX < 0 || LbX > 255 || LbY < 0 || LbY > 255) { continue; }
			const uint32 Word = (static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY);
			if (!BuildPaddedSnowControlPlanes(Word, PaddedIdx, PaddedWt)) { continue; }
			const bool bCoverageExpected = bApplyCoverage && BakedTerrain->HasCoverageRecord(Word);
			const bool bHaveCoverage = bApplyCoverage && ReadCoveragePlane(Word, Coverage);
			if (bCoverageExpected && !bHaveCoverage) { continue; }
			bAnyControl = true;
			for (int32 Y = 0; Y < TexelsPerBlock; ++Y)
			{
				const float SourceY = AcSurfaceMath::CenteredControlCoordinate(
					Y, TexelsPerBlock, BakedTerrain->GetControlResolution()) + 1.0f;
				for (int32 X = 0; X < TexelsPerBlock; ++X)
				{
					const float SourceX = AcSurfaceMath::CenteredControlCoordinate(
						X, TexelsPerBlock, BakedTerrain->GetControlResolution()) + 1.0f;
					const int32 Sx = FMath::Clamp(FMath::FloorToInt(SourceX + 0.5f),
						0, BakedTerrain->GetControlResolution() + 1);
					const int32 Sy = FMath::Clamp(FMath::FloorToInt(SourceY + 0.5f),
						0, BakedTerrain->GetControlResolution() + 1);
					const int32 PaddedRes = BakedTerrain->GetControlResolution() + 2;
					const int64 Source = (static_cast<int64>(Sy) * PaddedRes + Sx) *
						BakedTerrain->GetControlBytesPerTexel();
					const bool bBaseSnow = IsSnow[PaddedIdx[Source]];
					const bool bOverlaySnow = IsSnow[PaddedIdx[Source + 1]];
					// Match the terrain material's four half-texel, bilinear weight taps. The previous
					// nearest lookup quantized cleared snow boundaries to the control grid even though
					// the visible authored road edge underneath was smooth.
					const float Climate = AcWorldStreamerSurfacePrivate::SampleSnowGateClimate(bBaseSnow, bOverlaySnow,
						PaddedWt, PaddedRes, BakedTerrain->GetControlBytesPerTexel(), SourceX, SourceY, ClimateOverride);
					// OutGate starts zero-filled. Input resolution/coverage validation above still runs,
					// so unavailable data remains a retry, not a cached "dry" success.
					if (Climate <= 0.0f) { continue; }
					float SkyExposure = 1.0f;
					if (bHaveCoverage && BakedTerrain->GetCoverageResolution() > 0)
					{
						const int32 Cx = FMath::Min(BakedTerrain->GetCoverageResolution() - 1,
							(X * BakedTerrain->GetCoverageResolution()) / TexelsPerBlock);
						const int32 Cy = FMath::Min(BakedTerrain->GetCoverageResolution() - 1,
							(Y * BakedTerrain->GetCoverageResolution()) / TexelsPerBlock);
						const float RoofSdf = static_cast<float>(Coverage[
							(static_cast<int64>(Cy) * BakedTerrain->GetCoverageResolution() + Cx) * 4]) / 255.0f;
						SkyExposure = 1.0f - FMath::SmoothStep(0.35f, 0.65f, RoofSdf);
					}
					const float Gate = Climate * AcSurfaceMath::Clamp01(SkyExposure);
					const int32 DstX = BlockX * TexelsPerBlock + X;
					const int32 DstY = BlockY * TexelsPerBlock + Y;
					OutGate[DstY * AtlasRes + DstX] = static_cast<uint8>(
						FMath::RoundToInt(FMath::Clamp(Gate, 0.0f, 1.0f) * 255.0f));
				}
			}
		}
	}
	return bAnyControl;
}

bool UAcWorldStreamer::TrySampleEnvironmentSurface(uint32 LandblockWord,
	const FVector& AcLocalOrigin, float ClimateOverride, float& OutSnowClimate,
	float& OutSkyExposure, float& OutRoadWeight, uint8& OutTerrainType)
{
	OutSnowClimate = 0.0f;
	OutSkyExposure = 0.0f;
	OutRoadWeight = 0.0f;
	OutTerrainType = 0xff;
	if (!Assets || !BakedTerrain->IsCoverageWorldValid() || BakedTerrain->GetControlResolution() <= 0 ||
		AcLocalOrigin.X < 0.0f || AcLocalOrigin.X >= AcUtil::AcLandblockMeters ||
		AcLocalOrigin.Y < 0.0f || AcLocalOrigin.Y >= AcUtil::AcLandblockMeters)
	{
		return false;
	}
	const FAcEnvironmentSurfaceSemanticTile* Tile =
		ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid)
	{
		return false;
	}
	const int32 X = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.X / AcUtil::AcLandblockMeters * BakedTerrain->GetControlResolution()), 0, BakedTerrain->GetControlResolution() - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(
		AcLocalOrigin.Y / AcUtil::AcLandblockMeters * BakedTerrain->GetControlResolution()), 0, BakedTerrain->GetControlResolution() - 1);
	const int64 Source = (static_cast<int64>(Y) * BakedTerrain->GetControlResolution() + X) *
		BakedTerrain->GetControlBytesPerTexel();
	if (!Tile->IndexPlane.IsValidIndex(Source + 1) ||
		!Tile->WeightPlane.IsValidIndex(Source + 1))
	{
		return false;
	}
	// Copy the type bytes now: the neighbor sampling below may rehash the tile cache.
	const uint8 BaseTerrainType = Tile->IndexPlane[Source];
	const uint8 OverlayTerrainType = Tile->IndexPlane[Source + 1];
	const bool bBaseSnow = Assets->FindTerrainClimate(BaseTerrainType) ==
		EAcTerrainClimate::Snow;
	const bool bOverlaySnow = Assets->FindTerrainClimate(OverlayTerrainType) ==
		EAcTerrainClimate::Snow;
	const float WeightSourceX = AcLocalOrigin.X / AcUtil::AcLandblockMeters *
		static_cast<float>(BakedTerrain->GetControlResolution()) - 0.5f;
	const float WeightSourceY = AcLocalOrigin.Y / AcUtil::AcLandblockMeters *
		static_cast<float>(BakedTerrain->GetControlResolution()) - 0.5f;
	const float OverlayWeight = SampleBlurredSnowControlWeight(
		LandblockWord, WeightSourceX, WeightSourceY, 0);
	OutRoadWeight = SampleBlurredSnowControlWeight(
		LandblockWord, WeightSourceX, WeightSourceY, 1);
	OutTerrainType = OverlayWeight > 0.5f ? OverlayTerrainType : BaseTerrainType;
	// Neighbor sampling above can populate and rehash the bounded semantic-tile cache. Reacquire
	// the center before consulting its coverage record rather than retaining a stale TMap pointer.
	Tile = ResolveEnvironmentSurfaceSemanticTile(LandblockWord);
	if (!Tile || !Tile->bValid)
	{
		return false;
	}
	const float AuthoredClimate = AcSurfaceMath::SnowGate(bBaseSnow, bOverlaySnow,
		OverlayWeight, OutRoadWeight, 1.0f);
	OutSnowClimate = ClimateOverride >= 0.0f
		? AcSurfaceMath::Clamp01(ClimateOverride) * (1.0f - AcSurfaceMath::Clamp01(OutRoadWeight))
		: AuthoredClimate;

	OutSkyExposure = 1.0f;
	if (Tile->bCoverageRecordPresent)
	{
		const int32 CoverageX = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.X / AcUtil::AcLandblockMeters * BakedTerrain->GetCoverageResolution()), 0,
			BakedTerrain->GetCoverageResolution() - 1);
		const int32 CoverageY = FMath::Clamp(FMath::FloorToInt(
			AcLocalOrigin.Y / AcUtil::AcLandblockMeters * BakedTerrain->GetCoverageResolution()), 0,
			BakedTerrain->GetCoverageResolution() - 1);
		const int64 CoverageIndex =
			(static_cast<int64>(CoverageY) * BakedTerrain->GetCoverageResolution() + CoverageX) * 4;
		if (!Tile->CoveragePlane.IsValidIndex(CoverageIndex))
		{
			return false;
		}
		const float RoofSdf = static_cast<float>(Tile->CoveragePlane[CoverageIndex]) / 255.0f;
		OutSkyExposure = 1.0f - FMath::SmoothStep(0.35f, 0.65f, RoofSdf);
	}
	return true;
}

const UAcWorldStreamer::FAcEnvironmentSurfaceSemanticTile*
UAcWorldStreamer::ResolveEnvironmentSurfaceSemanticTile(uint32 LandblockWord)
{
	checkf(EnvironmentSurfaceSemanticUseSerial != MAX_uint64,
		TEXT("environment surface semantic cache serial exhausted"));
	if (FAcEnvironmentSurfaceSemanticTile* Existing =
		EnvironmentSurfaceSemanticTiles.Find(LandblockWord))
	{
		Existing->LastUseSerial = EnvironmentSurfaceSemanticUseSerial++;
		return Existing;
	}
	if (EnvironmentSurfaceSemanticTiles.Num() >= MaxEnvironmentSurfaceSemanticTiles)
	{
		uint32 OldestWord = 0;
		uint64 OldestSerial = MAX_uint64;
		for (const TPair<uint32, FAcEnvironmentSurfaceSemanticTile>& Pair :
			EnvironmentSurfaceSemanticTiles)
		{
			if (Pair.Value.LastUseSerial < OldestSerial)
			{
				OldestWord = Pair.Key;
				OldestSerial = Pair.Value.LastUseSerial;
			}
		}
		EnvironmentSurfaceSemanticTiles.Remove(OldestWord);
	}

	FAcEnvironmentSurfaceSemanticTile Tile;
	Tile.LastUseSerial = EnvironmentSurfaceSemanticUseSerial++;
	Tile.bCoverageRecordPresent = BakedTerrain->HasCoverageRecord(LandblockWord);
	Tile.bValid = ReadControlPlanes(LandblockWord, Tile.IndexPlane, Tile.WeightPlane) &&
		(!Tile.bCoverageRecordPresent ||
			ReadCoveragePlane(LandblockWord, Tile.CoveragePlane));
	return &EnvironmentSurfaceSemanticTiles.Add(LandblockWord, MoveTemp(Tile));
}

void UAcWorldStreamer::SetSnowShellWindow(bool bActive, uint32 CenterWord, int32 Radius)
{
	Radius = FMath::Max(Radius, 0);
	if (bSnowShellWindowActive == bActive && SnowShellCenterWord == CenterWord &&
		SnowShellWindowRadius == Radius)
	{
		return;
	}
	bSnowShellWindowActive = bActive;
	SnowShellCenterWord = CenterWord;
	SnowShellWindowRadius = Radius;
	const int32 CenterX = static_cast<int32>((CenterWord >> 8) & 0xff);
	const int32 CenterY = static_cast<int32>(CenterWord & 0xff);
	for (const TPair<uint32, TWeakObjectPtr<AActor>>& Pair : TerrainActors)
	{
		AActor* Actor = Pair.Value.Get();
		if (!Actor) { continue; }
		const int32 X = static_cast<int32>((Pair.Key >> 8) & 0xff);
		const int32 Y = static_cast<int32>(Pair.Key & 0xff);
		const bool bDesired = bActive && FMath::Abs(X - CenterX) <= Radius &&
			FMath::Abs(Y - CenterY) <= Radius;
		if (bDesired)
		{
			EnsureSnowShellForTerrain(Pair.Key, Actor);
		}
		else if (UProceduralMeshComponent* PMC = Actor->FindComponentByClass<UProceduralMeshComponent>())
		{
			if (PMC->GetProcMeshSection(1))
			{
				PMC->ClearMeshSection(1);
				PMC->SetMaterial(1, nullptr);
			}
		}
	}
}

void UAcWorldStreamer::EnsureSnowShellForTerrain(uint32 LandblockWord, AActor* Actor)
{
	if (!Actor || !Assets || !Assets->SnowShellMaterial || UsesDatOutdoors(LandblockWord)) { return; }
	// Issue #1015: generated terrain is a transient UStaticMesh now, so the shell sources the base
	// triangles from the mesh's CPU-readable render buffers (bAllowCpuAccess on the fast build) and
	// lives in its OWN UProceduralMeshComponent on the terrain actor (still section 1, so the
	// window clear path is unchanged). Imported terrain keeps the old behavior: its cooked mesh
	// has no CPU-readable index data, so it never grows a shell -- exactly as before.
	const UStaticMeshComponent* TerrainComponent = Actor->FindComponentByClass<UStaticMeshComponent>();
	const UStaticMesh* TerrainMesh = TerrainComponent ? TerrainComponent->GetStaticMesh() : nullptr;
	if (TerrainMesh == nullptr || TerrainMesh->GetRenderData() == nullptr ||
		TerrainMesh->GetRenderData()->LODResources.IsEmpty() ||
		// Generated terrain only (parity with the old PMC-gated path): the generated heightmesh
		// is a transient-package fast build, while imported terrain is a real cooked asset --
		// those never grew shells before and must not start now.
		TerrainMesh->GetOutermost() != GetTransientPackage())
	{
		return;
	}
	const FStaticMeshLODResources& Lod = TerrainMesh->GetRenderData()->LODResources[0];
	if (!Lod.IndexBuffer.GetAllowCPUAccess() || Lod.IndexBuffer.GetNumIndices() == 0 ||
		Lod.VertexBuffers.PositionVertexBuffer.GetNumVertices() == 0)
	{
		return;
	}
	UProceduralMeshComponent* PMC = Actor->FindComponentByClass<UProceduralMeshComponent>();
	if (PMC && PMC->GetProcMeshSection(1)) { return; }
	if (!PMC)
	{
		PMC = NewObject<UProceduralMeshComponent>(Actor);
		PMC->SetMobility(EComponentMobility::Static);
		PMC->SetupAttachment(Actor->GetRootComponent());
		PMC->RegisterComponent();
		PMC->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	const FPositionVertexBuffer& BasePositions = Lod.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& BaseVertices = Lod.VertexBuffers.StaticMeshVertexBuffer;
	const int32 NumBaseIndices = Lod.IndexBuffer.GetNumIndices();
	const uint32 NumBaseVertices = BasePositions.GetNumVertices();

	TArray<FVector> SnowPos;
	TArray<FVector> SnowNrm;
	TArray<FVector2D> SnowUV;
	TArray<int32> SnowTris;
	SnowPos.Reserve((NumBaseIndices / 3) *
		((SnowShellSubdivisions + 1) * (SnowShellSubdivisions + 2) / 2));
	SnowNrm.Reserve(SnowPos.Max());
	SnowUV.Reserve(SnowPos.Max());
	SnowTris.Reserve((NumBaseIndices / 3) *
		SnowShellSubdivisions * SnowShellSubdivisions * 3);
	struct FShellSourceVertex
	{
		FVector Position;
		FVector Normal;
	};
	for (int32 Tri = 0; Tri + 2 < NumBaseIndices; Tri += 3)
	{
		const uint32 IA = Lod.IndexBuffer.GetIndex(Tri);
		const uint32 IB = Lod.IndexBuffer.GetIndex(Tri + 1);
		const uint32 IC = Lod.IndexBuffer.GetIndex(Tri + 2);
		if (IA >= NumBaseVertices || IB >= NumBaseVertices || IC >= NumBaseVertices)
		{
			continue;
		}
		const FVector4f NormalA = BaseVertices.VertexTangentZ(IA);
		const FVector4f NormalB = BaseVertices.VertexTangentZ(IB);
		const FVector4f NormalC = BaseVertices.VertexTangentZ(IC);
		const FShellSourceVertex A{
			FVector(BasePositions.VertexPosition(IA)),
			FVector(NormalA.X, NormalA.Y, NormalA.Z) };
		const FShellSourceVertex B{
			FVector(BasePositions.VertexPosition(IB)),
			FVector(NormalB.X, NormalB.Y, NormalB.Z) };
		const FShellSourceVertex C{
			FVector(BasePositions.VertexPosition(IC)),
			FVector(NormalC.X, NormalC.Y, NormalC.Z) };
		TArray<int32, TInlineAllocator<SnowShellSubdivisions + 1>> RowStart;
		RowStart.SetNumUninitialized(SnowShellSubdivisions + 1);
		for (int32 I = 0; I <= SnowShellSubdivisions; ++I)
		{
			RowStart[I] = SnowPos.Num();
			for (int32 J = 0; J <= SnowShellSubdivisions - I; ++J)
			{
				const float WB = static_cast<float>(I) / SnowShellSubdivisions;
				const float WC = static_cast<float>(J) / SnowShellSubdivisions;
				const float WA = 1.0f - WB - WC;
				SnowPos.Add(A.Position * WA + B.Position * WB + C.Position * WC);
				SnowNrm.Add((A.Normal * WA + B.Normal * WB + C.Normal * WC).GetSafeNormal());
				SnowUV.Add(FVector2D::ZeroVector);
			}
		}
		for (int32 I = 0; I < SnowShellSubdivisions; ++I)
		{
			const int32 CellCount = SnowShellSubdivisions - I;
			for (int32 J = 0; J < CellCount; ++J)
			{
				const int32 P0 = RowStart[I] + J;
				const int32 P1 = RowStart[I + 1] + J;
				const int32 P2 = RowStart[I] + J + 1;
				SnowTris.Append({P0, P1, P2});
				if (J + 1 < CellCount)
				{
					const int32 P3 = RowStart[I + 1] + J + 1;
					SnowTris.Append({P1, P3, P2});
				}
			}
		}
	}
	if (SnowPos.Num() == 0 || SnowTris.Num() == 0) { return; }
	const TArray<FLinearColor> NoColors;
	const TArray<FProcMeshTangent> NoTangents;
	PMC->CreateMeshSection_LinearColor(1, SnowPos, SnowTris, SnowNrm, SnowUV,
		NoColors, NoTangents, /*bCreateCollision*/ false);
	if (UMaterialInstanceDynamic* SnowMID = UMaterialInstanceDynamic::Create(
		Assets->SnowShellMaterial, Actor))
	{
		if (SnowAccumulationTexture)
		{
			SnowMID->SetTextureParameterValue(TEXT("SnowDepthBuffer"), SnowAccumulationTexture);
			SnowMID->SetVectorParameterValue(TEXT("SnowBufferScale"), SnowAccumulationScale);
			SnowMID->SetVectorParameterValue(TEXT("SnowBufferOffset"), SnowAccumulationOffset);
		}
		PMC->SetMaterial(1, SnowMID);
	}
	UE_LOG(LogAcWorldStream, VeryVerbose, TEXT("created Ultra snow shell for landblock 0x%04X"),
		LandblockWord);
}
