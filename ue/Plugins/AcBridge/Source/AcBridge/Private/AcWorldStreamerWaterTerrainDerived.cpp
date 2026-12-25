// ============================================================================
// Terrain-derived water (issue #1164): the runtime water producer read from a landblock's
// terrain record (sea and standing-water types) where no ACWM region exists -- type weights,
// synthetic body/region ids, the derived ownership binding, and the water sheet + surface height.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWaterBuild.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamerWaterFlow.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

#include "GameFramework/Actor.h"

using AcUtil::AcToUe; // AC metres -> UE centimetres (the height table is in metres)

bool AcWaterBuild::HasTerrainDerivedWater(const FTerrainView& Terrain, uint32 Landblock)
{
	const FAcLandblockTerrain* T = Terrain.World.Find(Landblock);
	if (!T || Terrain.VertexDim <= 1 || T->Terrain.Num() != Terrain.VertexDim * Terrain.VertexDim)
	{
		return false;
	}
	for (const uint16 Word : T->Terrain)
	{
		if (AcWaterTerrainGrid::IsWaterTerrainType(static_cast<uint8>((Word >> 2) & 0x1f)))
		{
			return true;
		}
	}
	return false;
}

static AcWaterBuild::FTerrainView LiveTerrain(const FAcWorldStreamerState& State)
{
	return {State.WorldVertexDim, State.WorldCellSizeM, State.WorldHeightTable, State.WorldTerrain};
}

bool UAcWorldStreamer::HasTerrainDerivedWater(uint32 LandblockWord) const
{
	return AcWaterBuild::HasTerrainDerivedWater(LiveTerrain(State()), LandblockWord);
}

AcWaterBuild::FTerrain UAcWorldStreamer::CaptureWaterTerrain(uint32 Landblock) const
{
	check(IsInGameThread());
	AcWaterBuild::FTerrain Terrain;
	Terrain.VertexDim = State().WorldVertexDim;
	Terrain.CellSizeM = State().WorldCellSizeM;
	Terrain.HeightTable = State().WorldHeightTable;
	const int32 LbX = static_cast<int32>((Landblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Landblock & 0xffu);
	for (int32 X = FMath::Max(0, LbX - 2); X <= FMath::Min(0xff, LbX + 2); ++X)
	{
		for (int32 Y = FMath::Max(0, LbY - 2); Y <= FMath::Min(0xff, LbY + 2); ++Y)
		{
			const uint32 Word = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
			const FAcLandblockTerrain* World = State().WorldTerrain.Find(Word);
			if (World)
			{
				Terrain.World.Add(Word, *World);
			}
			const FAcLandblockTerrain* Rendered = FMath::Abs(X - LbX) <= 1 && FMath::Abs(Y - LbY) <= 1
				? FindRenderTerrain(Word) : nullptr;
			if (Rendered && Rendered != World)
			{
				Terrain.DatBlocks.Add(Word, *Rendered);
			}
		}
	}
	const int32 Cells = Terrain.VertexDim - 1;
	for (int32 Gx = FMath::Max(0, (LbX - 1) * Cells); Gx <= (LbX + 2) * Cells; ++Gx)
	{
		for (int32 Gy = FMath::Max(0, (LbY - 1) * Cells); Gy <= (LbY + 2) * Cells; ++Gy)
		{
			const uint32 Key = AcWorldStreamerWaterFlow::PackGlobalVertexKey(Gx, Gy);
			if (const FVector3f* Flow = State().RiverFlowField.Find(Key))
			{
				Terrain.RiverFlow.Add(Key, *Flow);
			}
		}
	}
	return Terrain;
}

bool UAcWorldStreamer::HasSeaWater(uint32 LandblockWord) const
{
	if (State().WorldVertexDim <= 1)
	{
		return false;
	}
	const int32 LbX = static_cast<int32>((LandblockWord >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(LandblockWord & 0xffu);
	const int32 Offsets[5][2] = {{0, 0}, {-1, 0}, {1, 0}, {0, -1}, {0, 1}};
	for (int32 OffsetIndex = 0; OffsetIndex < 5; ++OffsetIndex)
	{
		const int32 NeighborX = LbX + Offsets[OffsetIndex][0];
		const int32 NeighborY = LbY + Offsets[OffsetIndex][1];
		if (NeighborX < 0 || NeighborX > 0xff || NeighborY < 0 || NeighborY > 0xff)
		{
			continue;
		}
		const uint32 NeighborWord = (static_cast<uint32>(NeighborX) << 8) | static_cast<uint32>(NeighborY);
		const FAcLandblockTerrain* Terrain = State().WorldTerrain.Find(NeighborWord);
		if (!Terrain || Terrain->Terrain.Num() != State().WorldVertexDim * State().WorldVertexDim)
		{
			continue;
		}
		for (const uint16 Word : Terrain->Terrain)
		{
			const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1f);
			if (Type >= 0x12 && Type <= 0x14)
			{
				return true;
			}
		}
	}
	return false;
}

float AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(uint8 TerrainType)
{
	// Depth / body-kind signalling authored into the type (issue #1118 retail read: a dark deep
	// channel inside a lighter shallow body). This is the local depth response.
	// The separate sea exposure field controls how much ocean swell reaches it.
	switch (TerrainType)
	{
	case 0x14: return 1.0f;  // WaterDeepSea
	case 0x12: return 0.55f; // WaterShallowSea
	case 0x13: return 0.40f; // WaterShallowStillSea
	case 0x11: return 0.30f; // WaterStandingFresh
	case 0x10: return 0.30f; // WaterRunning left unmanaged by the offline reconstruction
	case 0x16: return 0.30f; // FauxWaterRunning: waterfall pools, fresh-water scale
	default: return 0.0f;
	}
}

void AcWaterBuild::SampleTerrainDerivedWater(const FTerrainView& Terrain, double AcXcm, double AcYcm,
	float& OutLandWeight, float& OutTypeWeight)
{
	OutLandWeight = 1.0f;
	OutTypeWeight = 0.0f;
	if (Terrain.VertexDim <= 1 || Terrain.CellSizeM <= 0.0f)
	{
		return;
	}
	const int32 CellDim = Terrain.VertexDim - 1;
	const double CellCm = static_cast<double>(Terrain.CellSizeM) * AcToUe;
	const double BlockCm = CellCm * CellDim;
	const int32 LbX = FMath::FloorToInt(static_cast<float>(AcXcm / BlockCm));
	const int32 LbY = FMath::FloorToInt(static_cast<float>(AcYcm / BlockCm));
	if (LbX < 0 || LbX > 0xff || LbY < 0 || LbY > 0xff)
	{
		return;
	}
	const FAcLandblockTerrain* T = Terrain.World.Find(
		(static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY));
	if (!T || T->Terrain.Num() != Terrain.VertexDim * Terrain.VertexDim)
	{
		return;
	}
	const double LocalX = AcXcm - LbX * BlockCm;
	const double LocalY = AcYcm - LbY * BlockCm;
	const int32 CellX = FMath::Clamp(FMath::FloorToInt(static_cast<float>(LocalX / CellCm)), 0, CellDim - 1);
	const int32 CellY = FMath::Clamp(FMath::FloorToInt(static_cast<float>(LocalY / CellCm)), 0, CellDim - 1);
	const float U = FMath::Clamp(static_cast<float>(LocalX / CellCm) - CellX, 0.0f, 1.0f);
	const float V = FMath::Clamp(static_cast<float>(LocalY / CellCm) - CellY, 0.0f, 1.0f);
	const int32 Corners[4][2] = {{CellX, CellY}, {CellX + 1, CellY}, {CellX, CellY + 1}, {CellX + 1, CellY + 1}};
	const float Blend[4] = {(1.0f - U) * (1.0f - V), U * (1.0f - V), (1.0f - U) * V, U * V};
	float Land = 0.0f;
	float WeightedType = 0.0f;
	float WaterBlend = 0.0f;
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const uint16 Word = T->Terrain[Corners[Corner][0] * Terrain.VertexDim + Corners[Corner][1]];
		const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1f);
		if (AcWaterTerrainGrid::IsWaterTerrainType(Type))
		{
			WaterBlend += Blend[Corner];
			WeightedType += Blend[Corner] * AcWaterTerrainGrid::TerrainDerivedWaterTypeWeight(Type);
		}
		else
		{
			Land += Blend[Corner];
		}
	}
	OutLandWeight = FMath::Clamp(Land, 0.0f, 1.0f);
	OutTypeWeight = WaterBlend > 1.0e-6f ? FMath::Clamp(WeightedType / WaterBlend, 0.0f, 1.0f) : 0.0f;
}

void UAcWorldStreamer::SampleTerrainDerivedWater(double AcXcm, double AcYcm,
	float& OutLandWeight, float& OutTypeWeight) const
{
	AcWaterBuild::SampleTerrainDerivedWater(LiveTerrain(State()), AcXcm, AcYcm, OutLandWeight, OutTypeWeight);
}

FAcWaterDigest UAcWorldStreamer::TerrainDerivedWaterBodyId()
{
	// A tagged synthetic digest (not a content hash): 32 ASCII bytes, fixed, nonzero.
	static const char Tag[33] = "MattekarWaterTerrainDerivedBody1";
	FAcWaterDigest Digest;
	for (int32 Index = 0; Index < 32; ++Index)
	{
		Digest.Bytes[Index] = static_cast<uint8>(Tag[Index]);
	}
	return Digest;
}

FAcWaterDigest UAcWorldStreamer::TerrainDerivedWaterRegionId(uint32 LandblockWord)
{
	// Tag (24 bytes) + landblock word (little-endian) + a constant sentinel: unique per landblock,
	// distinct from every SHA-256 ACWM region id by construction (ASCII prefix).
	static const char Tag[25] = "MattekarWaterDerivedRgn1";
	FAcWaterDigest Digest;
	for (int32 Index = 0; Index < 24; ++Index)
	{
		Digest.Bytes[Index] = static_cast<uint8>(Tag[Index]);
	}
	Digest.Bytes[24] = static_cast<uint8>(LandblockWord & 0xffu);
	Digest.Bytes[25] = static_cast<uint8>((LandblockWord >> 8) & 0xffu);
	Digest.Bytes[26] = static_cast<uint8>((LandblockWord >> 16) & 0xffu);
	Digest.Bytes[27] = static_cast<uint8>((LandblockWord >> 24) & 0xffu);
	Digest.Bytes[28] = 0xa5;
	Digest.Bytes[29] = 0x5a;
	Digest.Bytes[30] = 0xa5;
	Digest.Bytes[31] = 0x5a;
	return Digest;
}

bool UAcWorldStreamer::PrepareTerrainDerivedWaterBinding(
	const FAcWaterArtifactGroup& Artifacts, uint32 BoundLandblock,
	uint64 CandidateGeneration, FAcWaterTerrainOwnershipBindingV1& OutBinding,
	FString& OutError)
{
	check(IsInGameThread());
	OutBinding = {};
	OutError.Reset();
	const TWeakObjectPtr<AActor>* Terrain = State().TerrainActors.Find(BoundLandblock);
	const uint64 StreamGeneration = State().TerrainStreamGenerations.FindRef(BoundLandblock);
	if (Terrain == nullptr || !Terrain->IsValid() || StreamGeneration == 0 ||
		!IsLandblockRealized(BoundLandblock, false, 0))
	{
		OutError = TEXT("terrain-derived water binding requires a completely realized exterior landblock");
		return false;
	}
	if (CandidateGeneration == 0)
	{
		OutError = TEXT("terrain-derived water binding requires a nonzero candidate generation");
		return false;
	}
	if (Artifacts.GetMask().FindRegionByLandblock(BoundLandblock) != nullptr)
	{
		OutError = TEXT("terrain-derived water binding refused: the landblock has an ACWM region");
		return false;
	}
	if (!HasTerrainDerivedWater(BoundLandblock))
	{
		OutError = TEXT("terrain-derived water binding requires a terrain record with water-typed vertices");
		return false;
	}
	const int32 CellDim = State().WorldVertexDim - 1;
	const double BlockCm = static_cast<double>(State().WorldCellSizeM) * AcToUe * CellDim;
	const int32 LbX = static_cast<int32>((BoundLandblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(BoundLandblock & 0xffu);
	OutBinding.AcwmArtifactIdentity = Artifacts.GetMask().GetArtifactIdentity();
	OutBinding.BodyId = TerrainDerivedWaterBodyId();
	OutBinding.WakeOwner = 1;
	OutBinding.RegionId = TerrainDerivedWaterRegionId(BoundLandblock);
	OutBinding.CandidateGeneration = CandidateGeneration;
	OutBinding.StreamGeneration = StreamGeneration;
	OutBinding.OwnerEpoch = AllocateWaterOwnerEpoch();
	OutBinding.SourceLandblock = BoundLandblock;
	OutBinding.BoundLandblock = BoundLandblock;
	OutBinding.GridSide = AcWaterTerrainGrid::WaterTroughScanGridSide;
	OutBinding.MinimumXcm = static_cast<int32>(FMath::RoundToDouble(LbX * BlockCm));
	OutBinding.MinimumYcm = static_cast<int32>(FMath::RoundToDouble(LbY * BlockCm));
	OutBinding.MaximumXcm = static_cast<int32>(FMath::RoundToDouble((LbX + 1) * BlockCm));
	OutBinding.MaximumYcm = static_cast<int32>(FMath::RoundToDouble((LbY + 1) * BlockCm));
	OutBinding.bTerrainDerived = true;
	return true;
}

bool AcWaterBuild::FillTerrainDerivedCoverage(const FTerrainView& Terrain, FAcWaterTerrainOwnershipBindingV1& Binding)
{
	// The centre planes on the binding are the exact derived planes for the bound block; the
	// padded build recomputes them in place from the same function, so both agree texel for texel.
	const int32 N = static_cast<int32>(Binding.GridSide);
	const double TexelCm = static_cast<double>(Terrain.CellSizeM) * AcToUe * (Terrain.VertexDim - 1) / N;
	Binding.Coverage.SetNumUninitialized(N * N);
	Binding.Validity.Init(1, N * N);
	Binding.RouteBoundary.Init(0, N * N);
	Binding.ShoreBand.Init(255, N * N);
	bool bHasWater = false;
	for (int32 Row = 0; Row < N; ++Row)
	{
		for (int32 Col = 0; Col < N; ++Col)
		{
			float LandWeight = 1.0f;
			float TypeWeight = 0.0f;
			SampleTerrainDerivedWater(Terrain,
				Binding.MinimumXcm + (Col + 0.5) * TexelCm,
				Binding.MinimumYcm + (Row + 0.5) * TexelCm, LandWeight, TypeWeight);
			const uint8 Coverage = static_cast<uint8>(
				FMath::RoundToInt(255.0f * FMath::Clamp(1.0f - LandWeight, 0.0f, 1.0f)));
			Binding.Coverage[Row * N + Col] = Coverage;
			bHasWater |= Coverage != 0;
		}
	}
	return bHasWater;
}

bool AcWaterBuild::ResolveSheetVertexZ(const FTerrainView& Terrain, int32 LbX, int32 LbY, int32 GX, int32 GY,
	float& OutSheetZcm, bool& bOutWaterVertex)
{
	OutSheetZcm = 0.0f;
	bOutWaterVertex = false;
	const int32 VD = Terrain.VertexDim;
	if (VD <= 1 || Terrain.HeightTable.Num() == 0)
	{
		return false;
	}
	// Cross-block vertex access, exactly as the terrain mesh resolves its shared edge vertices:
	// grid coordinate -1 / VD map onto the neighbour's edge row. A missing neighbour record is
	// land (no height contribution).
	auto Resolve = [&](int32 X, int32 Y, const FAcLandblockTerrain*& OutRecord, int32& OutIndex)
	{
		int32 BX, BY, VX, VY;
		AcTerrainMath::AcNeighborVertex(LbX, LbY, X, Y, VD, BX, BY, VX, VY);
		OutRecord = nullptr;
		if (BX >= 0 && BX <= 0xff && BY >= 0 && BY <= 0xff)
		{
			OutRecord = Terrain.World.Find((static_cast<uint32>(BX) << 8) | static_cast<uint32>(BY));
		}
		if (OutRecord && (OutRecord->Terrain.Num() != VD * VD || OutRecord->Height.Num() != VD * VD))
		{
			OutRecord = nullptr;
		}
		OutIndex = VX * VD + VY;
	};
	auto IsWaterAt = [&](int32 X, int32 Y)
	{
		const FAcLandblockTerrain* R = nullptr;
		int32 Index = 0;
		Resolve(X, Y, R, Index);
		return R != nullptr &&
			AcWaterTerrainGrid::IsWaterTerrainType(static_cast<uint8>((R->Terrain[Index] >> 2) & 0x1f));
	};
	auto HeightAt = [&](int32 X, int32 Y)
	{
		const FAcLandblockTerrain* R = nullptr;
		int32 Index = 0;
		Resolve(X, Y, R, Index);
		return R ? Terrain.HeightTable[R->Height[Index]] * AcToUe : 0.0f;
	};
	if (IsWaterAt(GX, GY))
	{
		bOutWaterVertex = true;
		OutSheetZcm = HeightAt(GX, GY);
		return true;
	}
	float Lowest = TNumericLimits<float>::Max();
	for (int32 Dx = -1; Dx <= 1; ++Dx)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			if ((Dx == 0 && Dy == 0) || !IsWaterAt(GX + Dx, GY + Dy))
			{
				continue;
			}
			Lowest = FMath::Min(Lowest, HeightAt(GX + Dx, GY + Dy));
		}
	}
	if (Lowest < TNumericLimits<float>::Max())
	{
		OutSheetZcm = Lowest;
		return true;
	}
	return false;
}

bool UAcWorldStreamer::GetWaterSurfaceHeightAtAcCm(double AcXcm, double AcYcm,
	float& OutHeightCm) const
{
	OutHeightCm = 0.0f;
	if (State().WorldVertexDim <= 1 || State().WorldCellSizeM <= 0.0f || State().WorldHeightTable.Num() == 0)
	{
		return false;
	}
	const int32 CellDim = State().WorldVertexDim - 1;
	const double CellCm = static_cast<double>(State().WorldCellSizeM) * AcToUe;
	const double BlockCm = CellCm * CellDim;
	const int32 LbX = FMath::FloorToInt(static_cast<float>(AcXcm / BlockCm));
	const int32 LbY = FMath::FloorToInt(static_cast<float>(AcYcm / BlockCm));
	if (LbX < 0 || LbX > 0xff || LbY < 0 || LbY > 0xff)
	{
		return false;
	}
	const FAcLandblockTerrain* T = State().WorldTerrain.Find(
		(static_cast<uint32>(LbX) << 8) | static_cast<uint32>(LbY));
	if (!T || T->Terrain.Num() != State().WorldVertexDim * State().WorldVertexDim ||
		T->Height.Num() != State().WorldVertexDim * State().WorldVertexDim)
	{
		return false;
	}
	const double LocalX = AcXcm - LbX * BlockCm;
	const double LocalY = AcYcm - LbY * BlockCm;
	const int32 CellX = FMath::Clamp(FMath::FloorToInt(static_cast<float>(LocalX / CellCm)), 0, CellDim - 1);
	const int32 CellY = FMath::Clamp(FMath::FloorToInt(static_cast<float>(LocalY / CellCm)), 0, CellDim - 1);
	// The same cell rule the derived sheet renders: a cell carries water when any corner is
	// water-typed and every corner resolves a sheet height. Bilinear across the four corners.
	float CornerZ[4] = {0.0f, 0.0f, 0.0f, 0.0f};
	bool bAnyWater = false;
	const int32 Corners[4][2] = {{CellX, CellY}, {CellX + 1, CellY}, {CellX, CellY + 1}, {CellX + 1, CellY + 1}};
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		bool bWater = false;
		if (!AcWaterBuild::ResolveSheetVertexZ(LiveTerrain(State()), LbX, LbY, Corners[Corner][0], Corners[Corner][1],
			CornerZ[Corner], bWater))
		{
			return false;
		}
		bAnyWater |= bWater;
	}
	if (!bAnyWater)
	{
		return false;
	}
	const float U = FMath::Clamp(static_cast<float>(LocalX / CellCm) - CellX, 0.0f, 1.0f);
	const float V = FMath::Clamp(static_cast<float>(LocalY / CellCm) - CellY, 0.0f, 1.0f);
	OutHeightCm = FMath::Lerp(FMath::Lerp(CornerZ[0], CornerZ[1], U),
		FMath::Lerp(CornerZ[2], CornerZ[3], U), V);
	return true;
}

bool AcWaterBuild::IsRuntimeSeaCell(const FTerrainView& Terrain, uint32 Landblock, int32 CellX, int32 CellY)
{
	constexpr float MaxLevelSpanCm = 300.0f; // the tiles' own cascade guard
	const int32 VD = Terrain.VertexDim;
	const FAcLandblockTerrain* T = Terrain.World.Find(Landblock);
	if (!T || VD <= 1 || T->Terrain.Num() != VD * VD) { return false; }
	const FIntPoint Corners[4] = {{CellX, CellY}, {CellX + 1, CellY}, {CellX, CellY + 1}, {CellX + 1, CellY + 1}};
	bool bSea = false;
	for (const FIntPoint& Corner : Corners)
	{
		const uint8 Type = static_cast<uint8>((T->Terrain[Corner.X * VD + Corner.Y] >> 2) & 0x1f);
		bSea |= Type >= 0x12 && Type <= 0x14;
	}
	if (!bSea) { return false; }
	float Lowest = TNumericLimits<float>::Max();
	float Highest = TNumericLimits<float>::Lowest();
	for (const FIntPoint& Corner : Corners)
	{
		float SheetZcm = 0.0f;
		bool bWater = false;
		if (!ResolveSheetVertexZ(Terrain, static_cast<int32>((Landblock >> 8) & 0xffu), static_cast<int32>(Landblock & 0xffu),
			Corner.X, Corner.Y, SheetZcm, bWater))
		{
			return false;
		}
		Lowest = FMath::Min(Lowest, SheetZcm);
		Highest = FMath::Max(Highest, SheetZcm);
	}
	return Highest - Lowest <= MaxLevelSpanCm;
}

TArray<bool> AcWaterBuild::BuildRuntimeSeaTexels(
	const FTerrainView& Terrain, const FAcWaterTerrainOwnershipBindingV1& Binding)
{
	const int32 N = static_cast<int32>(Binding.GridSide);
	const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	const int32 M = N + 2 * G;
	const int32 Cells = Terrain.VertexDim - 1;
	TArray<bool> Texels;
	Texels.SetNumZeroed(M * M);
	if (N <= 0 || Cells <= 0) { return Texels; }
	const int32 LbX = static_cast<int32>((Binding.BoundLandblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Binding.BoundLandblock & 0xffu);
	// The gutter is less than a block wide, so every texel is in the 3x3 blocks around this one.
	const int32 Side = 3 * Cells;
	const auto CellOf = [&](int32 Texel) { return (Texel - G + N) * Cells / N; };
	TArray<bool> Sea;
	Sea.SetNumZeroed(Side * Side);
	for (int32 Y = CellOf(0); Y <= CellOf(M - 1); ++Y)
	{
		for (int32 X = CellOf(0); X <= CellOf(M - 1); ++X)
		{
			const int32 BlockX = LbX + X / Cells - 1;
			const int32 BlockY = LbY + Y / Cells - 1;
			if (BlockX < 0 || BlockX > 0xff || BlockY < 0 || BlockY > 0xff) { continue; }
			Sea[Y * Side + X] = IsRuntimeSeaCell(Terrain,
				(static_cast<uint32>(BlockX) << 8) | static_cast<uint32>(BlockY), X % Cells, Y % Cells);
		}
	}
	for (int32 Row = 0; Row < M; ++Row)
	{
		for (int32 Col = 0; Col < M; ++Col)
		{
			Texels[Row * M + Col] = Sea[CellOf(Row) * Side + CellOf(Col)];
		}
	}
	return Texels;
}

void AcWaterBuild::AddRuntimeSeaCoverage(const FTerrainView& Terrain, FAcWaterTerrainOwnershipBindingV1& Binding)
{
	const int32 N = static_cast<int32>(Binding.GridSide);
	if (N <= 0 || Binding.Coverage.Num() != N * N || Binding.Validity.Num() != N * N ||
		Binding.RouteBoundary.Num() != N * N)
	{
		return;
	}
	const int32 G = AcWaterTerrainGrid::WaterOwnershipGutter(Binding.GridSide);
	const TArray<bool> Sea = BuildRuntimeSeaTexels(Terrain, Binding);
	const double TexelXcm = static_cast<double>(Binding.MaximumXcm - Binding.MinimumXcm) / N;
	const double TexelYcm = static_cast<double>(Binding.MaximumYcm - Binding.MinimumYcm) / N;
	for (int32 Row = 0; Row < N; ++Row)
	{
		for (int32 Col = 0; Col < N; ++Col)
		{
			if (!Sea[(Row + G) * (N + 2 * G) + Col + G]) { continue; }
			float LandWeight = 1.0f;
			float TypeWeight = 0.0f;
			SampleTerrainDerivedWater(Terrain, Binding.MinimumXcm + (Col + 0.5) * TexelXcm,
				Binding.MinimumYcm + (Row + 0.5) * TexelYcm, LandWeight, TypeWeight);
			const int32 Index = Row * N + Col;
			Binding.Coverage[Index] = static_cast<uint8>(FMath::RoundToInt(255.0f * (1.0f - LandWeight)));
			Binding.Validity[Index] = 1;
			Binding.RouteBoundary[Index] = 0;
		}
	}
}

bool AcWaterBuild::BuildTerrainDerivedSheet(const FTerrainView& Terrain, uint32 Landblock,
	TArray<FVector>& OutPositionsAcCm, TArray<int32>& OutTriangles, bool bRuntimeSeaOnly)
{
	OutPositionsAcCm.Reset();
	OutTriangles.Reset();
	const FAcLandblockTerrain* T = Terrain.World.Find(Landblock);
	if (!T || Terrain.VertexDim <= 1 || Terrain.HeightTable.Num() == 0 ||
		T->Terrain.Num() != Terrain.VertexDim * Terrain.VertexDim ||
		T->Height.Num() != Terrain.VertexDim * Terrain.VertexDim)
	{
		return false;
	}
	const int32 VD = Terrain.VertexDim;
	const int32 CD = VD - 1;
	const float CellCm = Terrain.CellSizeM * AcToUe;
	const int32 LbX = static_cast<int32>((Landblock >> 8) & 0xffu);
	const int32 LbY = static_cast<int32>(Landblock & 0xffu);
	// Per-vertex sheet height (ResolveWaterSheetVertexZ): a water vertex keeps its authored
	// height; a land vertex takes the lowest water height among its eight neighbours (a land
	// corner of an emitted cell always has one: the cell's water corner is 8-adjacent to it).
	// Shared edge vertices see the same neighbourhood from both blocks, so the two sheets agree.
	TArray<float> SheetZ;
	TArray<bool> bWaterVertex;
	TArray<bool> bHasZ;
	SheetZ.SetNumZeroed(VD * VD);
	bWaterVertex.SetNumZeroed(VD * VD);
	bHasZ.SetNumZeroed(VD * VD);
	auto ResolveNeighbor = [&](int32 GX, int32 GY, const FAcLandblockTerrain*& OutRecord, int32& OutIndex)
	{
		int32 BX, BY, VX, VY;
		AcTerrainMath::AcNeighborVertex(LbX, LbY, GX, GY, VD, BX, BY, VX, VY);
		OutRecord = nullptr;
		if (BX >= 0 && BX <= 0xff && BY >= 0 && BY <= 0xff)
		{
			OutRecord = Terrain.World.Find((static_cast<uint32>(BX) << 8) | static_cast<uint32>(BY));
		}
		if (OutRecord && (OutRecord->Terrain.Num() != VD * VD || OutRecord->Height.Num() != VD * VD))
		{
			OutRecord = nullptr;
		}
		OutIndex = VX * VD + VY;
	};
	constexpr float MaxInlandCoplanarBankRiseCm = 400.0f;
	for (int32 X = 0; X < VD; ++X)
	{
		for (int32 Y = 0; Y < VD; ++Y)
		{
			const int32 Index = X * VD + Y;
			bool bWater = false;
			bHasZ[Index] = ResolveSheetVertexZ(Terrain, LbX, LbY, X, Y, SheetZ[Index], bWater);
			bWaterVertex[Index] = bWater;
			if (!bHasZ[Index] || bWater)
			{
				continue;
			}
			// Inland freshwater bodies (0x10/0x11/0x16) can have sloped retail terrain banks
			// (e.g. 0xB094). Keeping the sheet coplanar with a gentle bank slope (<= 4 m over
			// 24 m) prevents the sheet from slicing diagonally through M_AcTerrainSplat along
			// cell edges, while sea cells (0x12..0x14) stay level at sea height and steep cliffs
			// stay flat under the cliff. Uses the same 3x3 cross-block neighborhood on every
			// shared vertex so adjacent landblocks agree identically.
			bool bAnySeaNeighbor = false;
			for (int32 Dx = -1; Dx <= 1 && !bAnySeaNeighbor; ++Dx)
			{
				for (int32 Dy = -1; Dy <= 1 && !bAnySeaNeighbor; ++Dy)
				{
					if (Dx == 0 && Dy == 0) { continue; }
					const FAcLandblockTerrain* R = nullptr;
					int32 NbIndex = 0;
					ResolveNeighbor(X + Dx, Y + Dy, R, NbIndex);
					if (!R) { continue; }
					const uint8 Type = static_cast<uint8>((R->Terrain[NbIndex] >> 2) & 0x1f);
					if (Type >= 0x12 && Type <= 0x14)
					{
						bAnySeaNeighbor = true;
					}
				}
			}
			if (!bAnySeaNeighbor)
			{
				const float TerrainZcm = Terrain.HeightTable[T->Height[Index]] * AcToUe;
				if (TerrainZcm > SheetZ[Index] &&
					TerrainZcm - SheetZ[Index] <= MaxInlandCoplanarBankRiseCm)
				{
					SheetZ[Index] = TerrainZcm;
				}
			}
		}
	}
	TArray<int32> Remap;
	Remap.Init(INDEX_NONE, VD * VD);
	auto Emit = [&](int32 X, int32 Y) -> int32
	{
		const int32 Index = X * VD + Y;
		if (Remap[Index] == INDEX_NONE)
		{
			Remap[Index] = OutPositionsAcCm.Num();
			OutPositionsAcCm.Add(FVector(
				static_cast<double>(LbX) * CD * CellCm + static_cast<double>(X) * CellCm,
				static_cast<double>(LbY) * CD * CellCm + static_cast<double>(Y) * CellCm,
				SheetZ[Index]));
		}
		return Remap[Index];
	};
	for (int32 CellX = 0; CellX < CD; ++CellX)
	{
		for (int32 CellY = 0; CellY < CD; ++CellY)
		{
			const int32 LLi = CellX * VD + CellY;
			const int32 LRi = (CellX + 1) * VD + CellY;
			const int32 TLi = CellX * VD + CellY + 1;
			const int32 TRi = (CellX + 1) * VD + CellY + 1;
			if (!(bWaterVertex[LLi] || bWaterVertex[LRi] || bWaterVertex[TLi] || bWaterVertex[TRi]) ||
				!(bHasZ[LLi] && bHasZ[LRi] && bHasZ[TLi] && bHasZ[TRi]) ||
				(bRuntimeSeaOnly && !IsRuntimeSeaCell(Terrain, Landblock, CellX, CellY)))
			{
				continue;
			}
			const int32 LL = Emit(CellX, CellY);
			const int32 LR = Emit(CellX + 1, CellY);
			const int32 TL = Emit(CellX, CellY + 1);
			const int32 TR = Emit(CellX + 1, CellY + 1);
			int32 Indices[6];
			AcTerrainMath::AcCellTriangles(
				AcTerrainMath::AcSplitDir(LbX, LbY, CellX, CellY), LL, LR, TL, TR, Indices);
			OutTriangles.Append(Indices, 6);
		}
	}
	return !OutTriangles.IsEmpty();
}
