#include "AcFarTerrainMesh.h"

#include "AcSeasonCover.ush"
#include "AcAutumnMeadow.ush"
#include "MattekarMapRuntimeShared.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"
#include "Util/AcWinterShelter.h"

namespace AcFarTerrainMesh
{
	/** One far-terrain grid step (24 m at SamplesPerBlock = 8), in UE cm. */
	static constexpr float GridStepCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe / SamplesPerBlock;
	/** Authored 24 m cell step, in UE cm. */
	static constexpr float CellStepCm = AcUtil::AcLandblockMeters * AcUtil::AcToUe / 8.0f;
	/** Authored vertices between grid points (a landblock is 8 cells; 1 at SamplesPerBlock = 8). */
	static constexpr int32 VerticesPerStep = 8 / SamplesPerBlock;

	static bool InWorld(int32 X, int32 Y)
	{
		return X >= 0 && X <= 0xFF && Y >= 0 && Y <= 0xFF;
	}

	static int32 FloorDiv(int32 Value, int32 Divisor)
	{
		return Value >= 0 ? Value / Divisor : -((-Value + Divisor - 1) / Divisor);
	}

	/** A global grid point's height and type. A point on a landblock edge belongs to both neighbours (AC stores
	 *  the edge in each), so a missing record falls back to the one before it. */
	static bool SampleGrid(int32 GridX, int32 GridY, FVertexSampler Sample, float& OutHeightCm, uint8& OutType)
	{
		const int32 BlockX = FloorDiv(GridX, SamplesPerBlock);
		const int32 BlockY = FloorDiv(GridY, SamplesPerBlock);
		const int32 VertexX = (GridX - BlockX * SamplesPerBlock) * VerticesPerStep;
		const int32 VertexY = (GridY - BlockY * SamplesPerBlock) * VerticesPerStep;
		for (int32 StepX = 0; StepX <= (VertexX == 0 ? 1 : 0); ++StepX)
		{
			for (int32 StepY = 0; StepY <= (VertexY == 0 ? 1 : 0); ++StepY)
			{
				const int32 X = BlockX - StepX;
				const int32 Y = BlockY - StepY;
				if (InWorld(X, Y) && Sample((static_cast<uint32>(X) << 8) | static_cast<uint32>(Y),
					StepX ? 8 : VertexX, StepY ? 8 : VertexY, OutHeightCm, OutType))
				{
					return true;
				}
			}
		}
		return false;
	}

	/** Same edge-fallback lookup on the full 24 m authored vertex lattice (8 cells per landblock). */
	static bool SampleFineGrid(int32 FineX, int32 FineY, FVertexWordSampler SampleWord, float& OutHeightCm, uint16& OutWord)
	{
		const int32 BlockX = FloorDiv(FineX, 8);
		const int32 BlockY = FloorDiv(FineY, 8);
		const int32 VertexX = FineX - BlockX * 8;
		const int32 VertexY = FineY - BlockY * 8;
		for (int32 StepX = 0; StepX <= (VertexX == 0 ? 1 : 0); ++StepX)
		{
			for (int32 StepY = 0; StepY <= (VertexY == 0 ? 1 : 0); ++StepY)
			{
				const int32 X = BlockX - StepX;
				const int32 Y = BlockY - StepY;
				if (InWorld(X, Y) && SampleWord((static_cast<uint32>(X) << 8) | static_cast<uint32>(Y),
					StepX ? 8 : VertexX, StepY ? 8 : VertexY, OutHeightCm, OutWord))
				{
					return true;
				}
			}
		}
		return false;
	}

	uint64 DrawnBlocks(int32 TileX, int32 TileY, const FBlockRect& Window, const FBlockRect& Far)
	{
		return DrawnBlocks(TileX, TileY, Window, Far, [](uint32) { return true; });
	}

	uint64 DrawnBlocks(int32 TileX, int32 TileY, const FBlockRect& Window, const FBlockRect& Far,
		FBlockRealized IsRealized)
	{
		uint64 Drawn = 0;
		for (int32 LocalX = 0; LocalX < TileBlocks; ++LocalX)
		{
			for (int32 LocalY = 0; LocalY < TileBlocks; ++LocalY)
			{
				const int32 X = TileX * TileBlocks + LocalX;
				const int32 Y = TileY * TileBlocks + LocalY;
				if (!InWorld(X, Y) || !Far.Contains(X, Y))
				{
					continue;
				}
				const uint32 Word = (static_cast<uint32>(X) << 8) | static_cast<uint32>(Y);
				if (!Window.Contains(X, Y) || !IsRealized(Word))
				{
					Drawn |= 1ull << (LocalX * TileBlocks + LocalY);
				}
			}
		}
		return Drawn;
	}

	uint64 DrawnBlocks(int32 TileX, int32 TileY, TConstArrayView<FFarView> Views, FBlockRealized IsRealized)
	{
		uint64 Drawn = 0;
		uint64 Realized = 0;
		for (const FFarView& View : Views)
		{
			const uint64 Reached = DrawnBlocks(TileX, TileY, View.Far, View.Far, [](uint32) { return false; });
			Drawn |= Reached;
			const uint64 InWindow = DrawnBlocks(TileX, TileY, View.Window, View.Window, [](uint32) { return false; });
			Realized |= InWindow & ~DrawnBlocks(TileX, TileY, View.Window, View.Window, IsRealized);
		}
		return Drawn & ~Realized;
	}

	float WoodlandCanopy(uint16 TerrainWord)
	{
		const uint8 Type = static_cast<uint8>((TerrainWord >> 2) & 0x1fu);
		const bool bIsWater = (Type >= 16 && Type <= 20) || Type == 22;
		const bool bIsRoad = (TerrainWord & 3u) != 0;
		if (bIsWater || bIsRoad)
		{
			return 0.0f;
		}
		if (Type == 21)
		{
			return 1.0f; // ForestFloor
		}
		if (Type == 4)
		{
			return 0.40f; // MarshSparseSwamp scrub/trees
		}
		const uint32 Level = AcAutumnGround::WoodlandVertex(TerrainWord);
		if (Level >= 3)
		{
			return 0.92f; // Broadleaf / dense fir woodland stands
		}
		if (Level == 2)
		{
			return 0.65f; // Mixed woods
		}
		return 0.0f;
	}

	float WoodlandConiferShare(uint16 TerrainWord, double NorthM, float HeightM)
	{
		const uint8 Type = static_cast<uint8>((TerrainWord >> 2) & 0x1fu);
		const uint8 Slot = static_cast<uint8>(TerrainWord >> 11);
		// AC Region scenery slots (matched to AcAutumnGround::WoodlandVertex):
		// slots 10..13 on grassland/woods are dense fir/pine; slot 9 is mixed; 1..8/28/30 are broadleaf.
		if (Type == 1 || Type == 3 || Type == 9)
		{
			if (Slot >= 10 && Slot <= (Type == 9 ? 13 : 12))
			{
				return 0.92f;
			}
			if (Slot == 9)
			{
				return 0.52f;
			}
			if ((Slot >= 1 && Slot <= 7) || (Type == 9 && Slot == 8) ||
				(Type != 9 && Slot == 28) || (Type == 3 && Slot == 30))
			{
				// High elevation or far-north broadleaf stands blend in a touch of mountain pine.
				const float AlpineMix = FMath::Clamp((HeightM - 65.0f) / 110.0f, 0.0f, 1.0f) * 0.35f;
				return 0.10f + AlpineMix;
			}
		}
		// ForestFloor (21) and marsh scrub (4): blend conifer share naturally with elevation and northern latitude.
		const float ElevShare = FMath::Clamp((HeightM - 35.0f) / 95.0f, 0.0f, 1.0f);
		const float NorthShare = FMath::Clamp((static_cast<float>(NorthM) - 24000.0f) / 16000.0f, 0.0f, 1.0f);
		return FMath::Clamp(0.24f + ElevShare * 0.48f + NorthShare * 0.28f, 0.15f, 0.94f);
	}

	static float CellHash01(int32 X, int32 Y, uint32 Salt)
	{
		uint32 H = static_cast<uint32>(X) * 374761393u + static_cast<uint32>(Y) * 668265263u + Salt * 2246822519u;
		H = (H ^ (H >> 13)) * 1274126177u;
		H ^= (H >> 16);
		return static_cast<float>(H & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
	}

	FLinearColor TypeColor(uint8 Type)
	{
		return FLinearColor::FromSRGBColor(MattekarMapRuntimePrivate::TerrainColor(Type));
	}

	FLinearColor SeasonalTypeColor(uint8 Type, float SiteCover, float NormalZ)
	{
		FLinearColor Ground = TypeColor(Type);
		Ground.A = AcSeasonClamp01(SiteCover) * AcSeasonWinterSlopeMean(NormalZ);
		return Ground;
	}

	void BuildTile(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, FVertexSampler Sample,
		FCoverAffinity CoverAffinity, FTileMesh& Out)
	{
		const auto None = [](double, double) { return 0.0f; };
		BuildTile(TileX, TileY, Drawn, Window, Sample, CoverAffinity, None, None, Out);
	}

	void BuildTile(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, FVertexSampler Sample,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter, FTileMesh& Out)
	{
		Out = FTileMesh{};
		if (Drawn != 0)
		{
			FTileGround Ground;
			BuildTileGround(TileX, TileY, Sample, CoverAffinity, SpringArid, WinterShelter, Ground);
			BuildTileFaces(TileX, TileY, Drawn, Window, Ground, Out);
		}
	}

	/** Points a side of the tile's grid with a one-point border, for normals that match across tile edges. */
	static constexpr int32 BorderVerts = TileVerts + 2;

	static int32 BorderIndex(int32 I, int32 J)
	{
		return (I + 1) * BorderVerts + (J + 1);
	}

	template <typename ElementType>
	static void CopyArrayInto(TArray<ElementType>& Destination, const TArray<ElementType>& Source, int32 MinCapacity)
	{
		Destination.Reset();
		const int32 Needed = FMath::Max(MinCapacity, Source.Num());
		if (Destination.Max() < Needed)
		{
			Destination.Reserve(Needed);
		}
		Destination.Append(Source);
	}

	void BuildTileGround(int32 TileX, int32 TileY, FVertexSampler Sample, FCoverAffinity CoverAffinity,
		FSpringArid SpringArid, FWinterShelter WinterShelter, FTileGround& OutGround)
	{
		FBuildScratch Scratch;
		BuildTileGround(TileX, TileY, Sample, CoverAffinity, SpringArid, WinterShelter, OutGround, Scratch);
	}

	void BuildTileGround(int32 TileX, int32 TileY, FVertexSampler Sample, FCoverAffinity CoverAffinity,
		FSpringArid SpringArid, FWinterShelter WinterShelter, FTileGround& OutGround, FBuildScratch& Scratch)
	{
		OutGround.Reset();
		FTileMesh& Out = OutGround.Grid;
		TArray<float>& Heights = Scratch.GroundHeights;
		TArray<uint8>& Types = Scratch.GroundTypes;
		TArray<bool>& Valid = OutGround.Valid;
		constexpr int32 BorderCount = BorderVerts * BorderVerts;
		Heights.SetNumUninitialized(BorderCount, EAllowShrinking::No);
		Types.SetNumUninitialized(BorderCount, EAllowShrinking::No);
		Valid.SetNumUninitialized(BorderCount, EAllowShrinking::No);
		FMemory::Memzero(Heights.GetData(), BorderCount * sizeof(float));
		FMemory::Memzero(Types.GetData(), BorderCount * sizeof(uint8));
		FMemory::Memzero(Valid.GetData(), BorderCount * sizeof(bool));
		const int32 GridOriginX = TileX * TileBlocks * SamplesPerBlock;
		const int32 GridOriginY = TileY * TileBlocks * SamplesPerBlock;
		for (int32 I = 0; I < BorderVerts; ++I)
		{
			for (int32 J = 0; J < BorderVerts; ++J)
			{
				const int32 Index = I * BorderVerts + J;
				Valid[Index] = SampleGrid(GridOriginX + I - 1, GridOriginY + J - 1, Sample, Heights[Index], Types[Index]);
			}
		}
		const auto HeightAt = [&](int32 I, int32 J, float Fallback)
		{
			const int32 Index = BorderIndex(I, J);
			return Valid[Index] ? Heights[Index] : Fallback;
		};

		Out.Positions.Reserve(TileVerts * TileVerts);
		Out.Normals.Reserve(TileVerts * TileVerts);
		Out.Colors.Reserve(TileVerts * TileVerts);
		Out.SpringMeadow.Reserve(TileVerts * TileVerts);
		Out.AutumnMeadow.Reserve(TileVerts * TileVerts);
		Out.WaterMask.Reserve(TileVerts * TileVerts);
		Out.TileUV.Reserve(TileVerts * TileVerts);
		constexpr double InvTileSpan = 1.0 / static_cast<double>(TileVerts - 1);
		constexpr double MapSpan = static_cast<double>(MapResolution - 1);
		constexpr double InvMapRes = 1.0 / static_cast<double>(MapResolution);
		for (int32 I = 0; I < TileVerts; ++I)
		{
			const double TileU = (static_cast<double>(I) * InvTileSpan * MapSpan + 0.5) * InvMapRes;
			for (int32 J = 0; J < TileVerts; ++J)
			{
				const int32 Index = BorderIndex(I, J);
				const float Height = Heights[Index];
				// UE y runs against AC y, so the y slope changes sign.
				const float SlopeX = (HeightAt(I + 1, J, Height) - HeightAt(I - 1, J, Height)) / (2.0f * GridStepCm);
				const float SlopeY = -(HeightAt(I, J + 1, Height) - HeightAt(I, J - 1, Height)) / (2.0f * GridStepCm);
				Out.Positions.Add(FVector(I * GridStepCm, -J * GridStepCm, Height));
				const FVector Normal = FVector(-SlopeX, -SlopeY, 1.0).GetSafeNormal();
				Out.Normals.Add(Normal);
				const uint8 Type = Types[Index];
				const float NorthM = (GridOriginY + J) * GridStepCm / AcUtil::AcToUe;
				const double EastM = static_cast<double>(GridOriginX + I) * GridStepCm / AcUtil::AcToUe;
				const float HeightM = Height / AcUtil::AcToUe;
				const float Affinity = CoverAffinity(Type);
				const float Turf = AcSpringMeadowType(Type);
				float Meadow = Turf * AcSpringMeadowSlope(static_cast<float>(Normal.Z));
				const float Shelter = Affinity > 0.0f || Meadow > 0.0f ? WinterShelter(EastM, NorthM) : 0.0f;
				const float Arid = Turf > 0.0f ? SpringArid(EastM, NorthM) : 0.0f;
				const float Open = Turf > 0.0f ? AcAutumnGround::OpenAt(EastM, NorthM) : 0.0f;
				const float Oasis = AcOasisGrass(Arid, Turf) * Open;
				const float SiteCover = AcSeasonSiteCover(Affinity * AcOasisWinter(1.0f - Shelter, Oasis), NorthM, HeightM);
				Out.Colors.Add(SeasonalTypeColor(Type, SiteCover, static_cast<float>(Normal.Z)));
				float Autumn = 0.0f;
				if (Meadow > 0.0f)
				{
					Autumn = Meadow * AcSeasonSmoothStep(0.0f, 0.65f, Turf) * Open *
						AcOasisAutumn(AcAutumnExposure(Arid), Oasis);
					Meadow *= AcSeasonSpringAridMeadow(Arid * (1.0f - Oasis), 0.0f);
				}
				Out.SpringMeadow.Emplace(Meadow, AcSeasonSpringStage(NorthM, HeightM));
				Out.AutumnMeadow.Emplace(Autumn, AcAutumnStage(NorthM, HeightM));
				const bool bIsWater = (Type >= 16 && Type <= 20) || Type == 22;
				const bool bIsSea = Type >= 18 && Type <= 20;
				Out.WaterMask.Emplace(bIsWater ? 1.0 : 0.0, bIsSea ? 1.0 : 0.0);
				const double TileV = (static_cast<double>(J) * InvTileSpan * MapSpan + 0.5) * InvMapRes;
				Out.TileUV.Emplace(TileU, TileV);
			}
		}
	}

	void BuildTileFaces(int32 TileX, int32 TileY, uint64 Drawn, const FBlockRect& Window, const FTileGround& Ground,
		FTileMesh& Out)
	{
		int32 DrawnBlockCount = 0;
		int32 SkirtEdgeCount = 0;
		for (int32 LocalX = 0; LocalX < TileBlocks; ++LocalX)
		{
			for (int32 LocalY = 0; LocalY < TileBlocks; ++LocalY)
			{
				if ((Drawn & (1ull << (LocalX * TileBlocks + LocalY))) == 0)
				{
					continue;
				}
				++DrawnBlockCount;
				const int32 X = TileX * TileBlocks + LocalX;
				const int32 Y = TileY * TileBlocks + LocalY;
				SkirtEdgeCount += (Window.Contains(X - 1, Y) ? 1 : 0) + (Window.Contains(X + 1, Y) ? 1 : 0) +
					(Window.Contains(X, Y - 1) ? 1 : 0) + (Window.Contains(X, Y + 1) ? 1 : 0);
			}
		}
		if (DrawnBlockCount == 0)
		{
			Out.Reset();
			return;
		}
		const int32 ReservedVerts = Ground.Grid.Positions.Num() + SkirtEdgeCount * SamplesPerBlock * 2;
		const int32 ReservedIndices = DrawnBlockCount * SamplesPerBlock * SamplesPerBlock * 6 +
			SkirtEdgeCount * SamplesPerBlock * 12;
		CopyArrayInto(Out.Positions, Ground.Grid.Positions, ReservedVerts);
		CopyArrayInto(Out.Normals, Ground.Grid.Normals, ReservedVerts);
		CopyArrayInto(Out.Colors, Ground.Grid.Colors, ReservedVerts);
		CopyArrayInto(Out.SpringMeadow, Ground.Grid.SpringMeadow, ReservedVerts);
		CopyArrayInto(Out.AutumnMeadow, Ground.Grid.AutumnMeadow, ReservedVerts);
		CopyArrayInto(Out.WaterMask, Ground.Grid.WaterMask, ReservedVerts);
		CopyArrayInto(Out.TileUV, Ground.Grid.TileUV, ReservedVerts);
		Out.Triangles.Reset();
		if (Out.Triangles.Max() < ReservedIndices)
		{
			Out.Triangles.Reserve(ReservedIndices);
		}
		const auto Vertex = [](int32 I, int32 J) { return I * TileVerts + J; };
		// UE draws a triangle's front where (B - A) x (C - A), as FVector::CrossProduct computes it, points away
		// from the viewer (its left-handed axes), so ground seen from above winds with that product pointing down.
		// Respect AC's authored diagonal split (AcTerrainMath::AcSplitDir): true = NW-SE (B-D), false = SW-NE (A-C).
		const auto AddQuad = [&Out](int32 A, int32 B, int32 C, int32 D, bool bSplitNwSe)
		{
			if (bSplitNwSe)
			{
				Out.Triangles.Append({A, B, D, B, C, D});
			}
			else
			{
				Out.Triangles.Append({A, B, C, A, C, D});
			}
		};
		const auto AddSkirt = [&Out](int32 Top0, int32 Top1)
		{
			// Copies: an Add may reallocate the array its argument would otherwise point into.
			const FVector Drop(0.0, 0.0, SkirtDepthCm);
			const FVector Position0 = Out.Positions[Top0];
			const FVector Position1 = Out.Positions[Top1];
			const FVector Normal0 = Out.Normals[Top0];
			const FVector Normal1 = Out.Normals[Top1];
			const FLinearColor Color0 = Out.Colors[Top0];
			const FLinearColor Color1 = Out.Colors[Top1];
			const FVector2D Meadow0 = Out.SpringMeadow[Top0];
			const FVector2D Meadow1 = Out.SpringMeadow[Top1];
			const FVector2D Autumn0 = Out.AutumnMeadow[Top0];
			const FVector2D Autumn1 = Out.AutumnMeadow[Top1];
			const FVector2D Water0 = Out.WaterMask[Top0];
			const FVector2D Water1 = Out.WaterMask[Top1];
			const FVector2D TileUv0 = Out.TileUV[Top0];
			const FVector2D TileUv1 = Out.TileUV[Top1];
			const int32 Bottom0 = Out.Positions.Add(Position0 - Drop);
			Out.Normals.Add(Normal0);
			Out.Colors.Add(Color0);
			Out.SpringMeadow.Add(Meadow0);
			Out.AutumnMeadow.Add(Autumn0);
			Out.WaterMask.Add(Water0);
			Out.TileUV.Add(TileUv0);
			const int32 Bottom1 = Out.Positions.Add(Position1 - Drop);
			Out.Normals.Add(Normal1);
			Out.Colors.Add(Color1);
			Out.SpringMeadow.Add(Meadow1);
			Out.AutumnMeadow.Add(Autumn1);
			Out.WaterMask.Add(Water1);
			Out.TileUV.Add(TileUv1);
			// Both faces: the skirt is seen from the window on whichever side of the block it hangs.
			Out.Triangles.Append({Top0, Top1, Bottom1, Top0, Bottom1, Bottom0});
			Out.Triangles.Append({Top0, Bottom1, Top1, Top0, Bottom0, Bottom1});
		};
		for (int32 LocalX = 0; LocalX < TileBlocks; ++LocalX)
		{
			for (int32 LocalY = 0; LocalY < TileBlocks; ++LocalY)
			{
				if ((Drawn & (1ull << (LocalX * TileBlocks + LocalY))) == 0)
				{
					continue;
				}
				const int32 I0 = LocalX * SamplesPerBlock;
				const int32 J0 = LocalY * SamplesPerBlock;
				bool bComplete = true;
				for (int32 I = I0; I <= I0 + SamplesPerBlock && bComplete; ++I)
				{
					for (int32 J = J0; J <= J0 + SamplesPerBlock && bComplete; ++J)
					{
						bComplete = Ground.Valid[BorderIndex(I, J)];
					}
				}
				if (!bComplete)
				{
					continue;
				}
				const int32 X = TileX * TileBlocks + LocalX;
				const int32 Y = TileY * TileBlocks + LocalY;
				for (int32 SubX = 0; SubX < SamplesPerBlock; ++SubX)
				{
					for (int32 SubY = 0; SubY < SamplesPerBlock; ++SubY)
					{
						const int32 I = I0 + SubX;
						const int32 J = J0 + SubY;
						const bool bSplitNwSe = AcTerrainMath::AcSplitDir(
							X, Y, SubX * VerticesPerStep, SubY * VerticesPerStep);
						AddQuad(Vertex(I, J), Vertex(I + 1, J), Vertex(I + 1, J + 1), Vertex(I, J + 1), bSplitNwSe);
					}
				}
				for (int32 Step = 0; Step < SamplesPerBlock; ++Step)
				{
					if (Window.Contains(X - 1, Y)) { AddSkirt(Vertex(I0, J0 + Step), Vertex(I0, J0 + Step + 1)); }
					if (Window.Contains(X + 1, Y))
					{
						AddSkirt(Vertex(I0 + SamplesPerBlock, J0 + Step), Vertex(I0 + SamplesPerBlock, J0 + Step + 1));
					}
					if (Window.Contains(X, Y - 1)) { AddSkirt(Vertex(I0 + Step, J0), Vertex(I0 + Step + 1, J0)); }
					if (Window.Contains(X, Y + 1))
					{
						AddSkirt(Vertex(I0 + Step, J0 + SamplesPerBlock), Vertex(I0 + Step + 1, J0 + SamplesPerBlock));
					}
				}
			}
		}
		if (Out.Triangles.IsEmpty())
		{
			Out.Reset();
		}
	}

	void BuildTileMaps(int32 TileX, int32 TileY, FVertexWordSampler SampleWord, FTileMaps& OutMaps)
	{
		FBuildScratch Scratch;
		BuildTileMaps(TileX, TileY, SampleWord, OutMaps, Scratch);
	}

	void BuildTileMaps(int32 TileX, int32 TileY, FVertexWordSampler SampleWord, FTileMaps& OutMaps, FBuildScratch& Scratch)
	{
		constexpr int32 Pad = 4; // 4-cell (96 m) border so normals & cavity match identically across tile seams.
		constexpr int32 GridDim = MapResolution + Pad * 2;
		constexpr int32 GridCount = GridDim * GridDim;
		TArray<float>& Heights = Scratch.MapHeights;
		TArray<uint16>& Words = Scratch.MapWords;
		TArray<uint8>& Valid = Scratch.MapValid;
		Heights.SetNumUninitialized(GridCount, EAllowShrinking::No);
		Words.SetNumUninitialized(GridCount, EAllowShrinking::No);
		Valid.SetNumUninitialized(GridCount, EAllowShrinking::No);
		FMemory::Memzero(Heights.GetData(), GridCount * sizeof(float));
		FMemory::Memzero(Words.GetData(), GridCount * sizeof(uint16));
		FMemory::Memzero(Valid.GetData(), GridCount * sizeof(uint8));

		const int32 FineOriginX = TileX * TileBlocks * 8;
		const int32 FineOriginY = TileY * TileBlocks * 8;
		for (int32 GX = 0; GX < GridDim; ++GX)
		{
			for (int32 GY = 0; GY < GridDim; ++GY)
			{
				const int32 Idx = GX * GridDim + GY;
				Valid[Idx] = SampleFineGrid(FineOriginX + GX - Pad, FineOriginY + GY - Pad,
					SampleWord, Heights[Idx], Words[Idx]) ? 1 : 0;
			}
		}

		const auto GridIdx = [](int32 I, int32 J) { return (I + Pad) * GridDim + (J + Pad); };
		const auto HeightAt = [&](int32 I, int32 J, float Fallback) -> float
		{
			const int32 Idx = GridIdx(I, J);
			return Valid[Idx] ? Heights[Idx] : Fallback;
		};

		OutMaps.NormalCanopyPixels.SetNumUninitialized(MapResolution * MapResolution, EAllowShrinking::No);
		OutMaps.AlbedoFeaturePixels.SetNumUninitialized(MapResolution * MapResolution, EAllowShrinking::No);

		const FColor RoadTint(146, 134, 112, 255);
		static constexpr int32 CavityOffsets[8][2] = {
			{ -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 },
			{ -4, -4 }, { 4, -4 }, { -4, 4 }, { 4, 4 }
		};

		for (int32 J = 0; J < MapResolution; ++J)
		{
			for (int32 I = 0; I < MapResolution; ++I)
			{
				const int32 Idx = GridIdx(I, J);
				const float H = Heights[Idx];
				const uint16 Word = Words[Idx];
				const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1fu);

				// Sharp 24 m central-difference world normal (UE Y opposes AC Y).
				const float SlopeX = (HeightAt(I + 1, J, H) - HeightAt(I - 1, J, H)) / (2.0f * CellStepCm);
				const float SlopeY = -(HeightAt(I, J + 1, H) - HeightAt(I, J - 1, H)) / (2.0f * CellStepCm);
				const FVector Normal = FVector(-SlopeX, -SlopeY, 1.0).GetSafeNormal();

				// Macro terrain cavity / ridge exposure over ~48 m and ~96 m rings.
				float AvgH = 0.0f;
				for (int32 Ring = 0; Ring < 8; ++Ring)
				{
					AvgH += HeightAt(I + CavityOffsets[Ring][0], J + CavityOffsets[Ring][1], H);
				}
				AvgH *= 0.125f;
				const float DeltaMeters = (H - AvgH) / AcUtil::AcToUe;
				const float Cavity = FMath::Clamp(0.5f + DeltaMeters / 28.0f, 0.0f, 1.0f);

				const float Canopy = WoodlandCanopy(Word);

				const uint8 NormR = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt((static_cast<float>(Normal.X) * 0.5f + 0.5f) * 255.0f), 0, 255));
				const uint8 NormG = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt((static_cast<float>(Normal.Y) * 0.5f + 0.5f) * 255.0f), 0, 255));
				const uint8 CanopyB = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Canopy * 255.0f), 0, 255));
				const uint8 CavityA = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(Cavity * 255.0f), 0, 255));

				// Texture memory row = J (V / AC North), col = I (U / AC East).
				const int32 PixelIdx = J * MapResolution + I;
				OutMaps.NormalCanopyPixels[PixelIdx] = FColor(NormR, NormG, CanopyB, CavityA);

				FColor BaseCol = MattekarMapRuntimePrivate::TerrainColor(Type);
				const bool bIsWater = (Type >= 16 && Type <= 20) || Type == 22;
				const bool bIsSea = Type >= 18 && Type <= 20;
				const bool bIsRoad = !bIsWater && (Word & 3u) != 0;
				if (bIsRoad)
				{
					BaseCol.R = static_cast<uint8>(FMath::RoundToInt(FMath::Lerp(static_cast<float>(BaseCol.R), static_cast<float>(RoadTint.R), 0.72f)));
					BaseCol.G = static_cast<uint8>(FMath::RoundToInt(FMath::Lerp(static_cast<float>(BaseCol.G), static_cast<float>(RoadTint.G), 0.72f)));
					BaseCol.B = static_cast<uint8>(FMath::RoundToInt(FMath::Lerp(static_cast<float>(BaseCol.B), static_cast<float>(RoadTint.B), 0.72f)));
				}
				const uint8 FeatureA = bIsSea ? 255 : (bIsWater ? 128 : 0);
				OutMaps.AlbedoFeaturePixels[PixelIdx] = FColor(BaseCol.R, BaseCol.G, BaseCol.B, FeatureA);
			}
		}
	}

	void PaintAshAsNear(uint64 Blocks, TArray<FColor>& AlbedoFeaturePixels)
	{
		constexpr uint8 VolcanicAsh = 26;
		// Bluer than it looks: the far ground's material takes half the colour out (ac.FarTerrain.Saturation).
		const FColor NearAsh(109, 110, 130);
		const FColor MapAsh = MattekarMapRuntimePrivate::TerrainColor(VolcanicAsh);
		if (Blocks == 0 || AlbedoFeaturePixels.Num() != MapResolution * MapResolution)
		{
			return;
		}
		const auto IsIn = [Blocks](int32 I, int32 J)
		{
			// A vertex on the edge between two blocks belongs to both.
			for (const int32 X : {FMath::Max(I - 1, 0) / 8, FMath::Min(I / 8, TileBlocks - 1)})
			{
				for (const int32 Y : {FMath::Max(J - 1, 0) / 8, FMath::Min(J / 8, TileBlocks - 1)})
				{
					if (((Blocks >> (X * TileBlocks + Y)) & 1ull) != 0)
					{
						return true;
					}
				}
			}
			return false;
		};
		for (int32 J = 0; J < MapResolution; ++J)
		{
			for (int32 I = 0; I < MapResolution; ++I)
			{
				FColor& Pixel = AlbedoFeaturePixels[J * MapResolution + I];
				if (Pixel.R == MapAsh.R && Pixel.G == MapAsh.G && Pixel.B == MapAsh.B && Pixel.A == 0 && IsIn(I, J))
				{
					Pixel = FColor(NearAsh.R, NearAsh.G, NearAsh.B, Pixel.A);
				}
			}
		}
	}

	/** The forest cards' height grid: MapResolution with a border, for slopes and cards that reach past the tile. */
	static constexpr int32 CardGridPad = 3;
	static constexpr int32 CardGridDim = MapResolution + CardGridPad * 2;

	/** One drawn block's cards. */
	static void AppendBlockForestCards(int32 TileX, int32 TileY, uint64 Drawn, int32 LocalX, int32 LocalY,
		const FForestCardBlocks& Tile, FCoverAffinity CoverAffinity, FSpringArid SpringArid,
		FWinterShelter WinterShelter, FForestCardsMesh& Out)
	{
		static_assert(SamplesPerBlock == 8 && VerticesPerStep == 1,
			"BuildForestCards samples the full 24 m authored triangulation and assumes BuildTile uses the same lattice.");
		constexpr int32 Pad = CardGridPad;
		constexpr int32 GridDim = CardGridDim;
		const TArray<float>& Heights = Tile.Heights;
		const TArray<uint16>& Words = Tile.Words;
		const TArray<uint8>& Valid = Tile.Valid;
		const int32 FineOriginX = TileX * TileBlocks * 8;
		const int32 FineOriginY = TileY * TileBlocks * 8;
		const auto GridIdx = [](int32 I, int32 J) { return (I + Pad) * GridDim + (J + Pad); };
		const auto HeightAt = [&](int32 I, int32 J, float Fallback) -> float
		{
			const int32 Idx = GridIdx(I, J);
			return Valid[Idx] ? Heights[Idx] : Fallback;
		};
		const auto CanopyAt = [&](int32 I, int32 J) -> float
		{
			const int32 Idx = GridIdx(I, J);
			return Valid[Idx] ? WoodlandCanopy(Words[Idx]) : 0.0f;
		};
		const auto InAllowedArea = [&](float FloatI, float FloatJ) -> bool
		{
			const int32 CellI = FMath::FloorToInt(FloatI);
			const int32 CellJ = FMath::FloorToInt(FloatJ);
			const int32 BlockX = FloorDiv(CellI, 8);
			const int32 BlockY = FloorDiv(CellJ, 8);
			// Never overhang into an undrawn block inside this tile (such as the streamed window cutout).
			if (BlockX >= 0 && BlockX < TileBlocks && BlockY >= 0 && BlockY < TileBlocks)
			{
				return (Drawn & (1ull << (BlockX * TileBlocks + BlockY))) != 0;
			}
			return true;
		};
		// Exact far-terrain triangle surface lookup matching BuildTile's AcSplitDir triangulation.
		const auto SampleSurface = [&](float FloatI, float FloatJ, float& OutZ, float& OutNormalZ, float& OutCanopy) -> bool
		{
			const int32 CellI = FMath::FloorToInt(FloatI);
			const int32 CellJ = FMath::FloorToInt(FloatJ);
			if (CellI < -Pad || CellI >= MapResolution - 1 + Pad ||
				CellJ < -Pad || CellJ >= MapResolution - 1 + Pad)
			{
				return false;
			}
			const int32 Idx00 = GridIdx(CellI, CellJ);
			const int32 Idx10 = GridIdx(CellI + 1, CellJ);
			const int32 Idx01 = GridIdx(CellI, CellJ + 1);
			const int32 Idx11 = GridIdx(CellI + 1, CellJ + 1);
			if (!Valid[Idx00] || !Valid[Idx10] || !Valid[Idx01] || !Valid[Idx11])
			{
				return false;
			}
			const float Fx = FMath::Clamp(FloatI - static_cast<float>(CellI), 0.0f, 1.0f);
			const float Fy = FMath::Clamp(FloatJ - static_cast<float>(CellJ), 0.0f, 1.0f);
			const float H00 = Heights[Idx00];
			const float H10 = Heights[Idx10];
			const float H01 = Heights[Idx01];
			const float H11 = Heights[Idx11];
			const float C00 = WoodlandCanopy(Words[Idx00]);
			const float C10 = WoodlandCanopy(Words[Idx10]);
			const float C01 = WoodlandCanopy(Words[Idx01]);
			const float C11 = WoodlandCanopy(Words[Idx11]);

			const int32 GlobalCellI = FineOriginX + CellI;
			const int32 GlobalCellJ = FineOriginY + CellJ;
			const int32 GlobalBlockX = FloorDiv(GlobalCellI, 8);
			const int32 GlobalBlockY = FloorDiv(GlobalCellJ, 8);
			const int32 SubCellX = GlobalCellI - GlobalBlockX * 8;
			const int32 SubCellY = GlobalCellJ - GlobalBlockY * 8;
			const bool bSplitNwSe = AcTerrainMath::AcSplitDir(GlobalBlockX, GlobalBlockY, SubCellX, SubCellY);

			float SlopeX = 0.0f;
			float SlopeY = 0.0f;
			if (bSplitNwSe)
			{
				if (Fx + Fy <= 1.0f)
				{
					OutZ = H00 + Fx * (H10 - H00) + Fy * (H01 - H00);
					OutCanopy = C00 + Fx * (C10 - C00) + Fy * (C01 - C00);
					SlopeX = (H10 - H00) / CellStepCm;
					SlopeY = (H01 - H00) / CellStepCm;
				}
				else
				{
					OutZ = H11 + (1.0f - Fx) * (H01 - H11) + (1.0f - Fy) * (H10 - H11);
					OutCanopy = C11 + (1.0f - Fx) * (C01 - C11) + (1.0f - Fy) * (C10 - C11);
					SlopeX = (H11 - H01) / CellStepCm;
					SlopeY = (H11 - H10) / CellStepCm;
				}
			}
			else
			{
				if (Fx >= Fy)
				{
					OutZ = H00 + Fx * (H10 - H00) + Fy * (H11 - H10);
					OutCanopy = C00 + Fx * (C10 - C00) + Fy * (C11 - C10);
					SlopeX = (H10 - H00) / CellStepCm;
					SlopeY = (H11 - H10) / CellStepCm;
				}
				else
				{
					OutZ = H00 + Fy * (H01 - H00) + Fx * (H11 - H01);
					OutCanopy = C00 + Fy * (C01 - C00) + Fx * (C11 - C01);
					SlopeX = (H11 - H01) / CellStepCm;
					SlopeY = (H01 - H00) / CellStepCm;
				}
			}
			OutNormalZ = FMath::InvSqrt(1.0f + SlopeX * SlopeX + SlopeY * SlopeY);
			return true;
		};

		// Walk the landblock on a 48 m (2-cell) lattice with deterministic jitter so stands never form rows.
		// Convex hill crests and woodland borders get dense coverage so distant skylines read as real forests.
		constexpr float BaseSinkCm = 320.0f;
		constexpr float MinSurfaceNormalZ = 0.74f;
		constexpr float MinSpanCanopy = 0.25f;
		constexpr float MaxVerticalReliefCm = 900.0f;
		constexpr float TrimmedEdgeInsetCm = 150.0f;
		constexpr float MinCardWidthCm = 900.0f;
		constexpr int32 SpanProbeSteps = 8;
		constexpr int32 StripSegments = 4;
		const int32 I0 = LocalX * 8;
		const int32 J0 = LocalY * 8;
		for (int32 SubX = 1; SubX < 8; SubX += 2)
		{
			for (int32 SubY = 1; SubY < 8; SubY += 2)
			{
				const int32 I = I0 + SubX;
				const int32 J = J0 + SubY;
				const int32 Idx = GridIdx(I, J);
				if (!Valid[Idx])
				{
					continue;
				}
				const uint16 Word = Words[Idx];
				const float Canopy = WoodlandCanopy(Word);
				if (Canopy < 0.40f)
				{
					continue;
				}
				const float H = Heights[Idx];
				const float SlopeX = (HeightAt(I + 1, J, H) - HeightAt(I - 1, J, H)) / (2.0f * CellStepCm);
				const float SlopeY = -(HeightAt(I, J + 1, H) - HeightAt(I, J - 1, H)) / (2.0f * CellStepCm);
				const FVector Normal = FVector(-SlopeX, -SlopeY, 1.0).GetSafeNormal();
				// Skip sheer cliff faces where distant trees would jut out of rock walls.
				if (Normal.Z < 0.68)
				{
					continue;
				}

				// Ridge convexity over 48 m ring + forest-boundary detection.
				const float Avg48 = 0.25f * (
					HeightAt(I - 2, J, H) + HeightAt(I + 2, J, H) +
					HeightAt(I, J - 2, H) + HeightAt(I, J + 2, H));
				const float DeltaMeters = (H - Avg48) / AcUtil::AcToUe;
				const float RidgeExposure = FMath::Clamp(0.5f + DeltaMeters / 12.0f, 0.0f, 1.0f);
				const bool bIsRidge = DeltaMeters > 0.8f;
				const bool bIsForestEdge =
					CanopyAt(I - 2, J) < 0.20f || CanopyAt(I + 2, J) < 0.20f ||
					CanopyAt(I, J - 2) < 0.20f || CanopyAt(I, J + 2) < 0.20f;

				const int32 GlobalI = FineOriginX + I;
				const int32 GlobalJ = FineOriginY + J;
				const float KeepRoll = CellHash01(GlobalI, GlobalJ, 11u);
				const float KeepProb = (bIsRidge || bIsForestEdge)
					? FMath::Lerp(0.76f, 0.96f, Canopy)
					: FMath::Lerp(0.36f, 0.62f, Canopy);
				if (KeepRoll > KeepProb)
				{
					continue;
				}

				float JitterI = (CellHash01(GlobalI, GlobalJ, 23u) - 0.5f) * 1.15f;
				float JitterJ = (CellHash01(GlobalI, GlobalJ, 37u) - 0.5f) * 1.15f;
				float CenterI = static_cast<float>(I) + JitterI;
				float CenterJ = static_cast<float>(J) + JitterJ;
				float CenterZ = H;
				float CenterNormalZ = static_cast<float>(Normal.Z);
				float CenterCanopy = Canopy;
				if (!InAllowedArea(CenterI, CenterJ) ||
					!SampleSurface(CenterI, CenterJ, CenterZ, CenterNormalZ, CenterCanopy) ||
					CenterNormalZ < MinSurfaceNormalZ || CenterCanopy < 0.30f)
				{
					// Jitter landed on a cliff rim or outside woodland: pull back to the unjittered vertex.
					JitterI = 0.0f;
					JitterJ = 0.0f;
					CenterI = static_cast<float>(I);
					CenterJ = static_cast<float>(J);
					CenterZ = H;
				}
				const float LocalPosX = CenterI * CellStepCm;
				const float LocalPosY = -CenterJ * CellStepCm;
				const float LocalPosZ = CenterZ;

				const double EastM = static_cast<double>(FineOriginX + CenterI) * (AcUtil::AcLandblockMeters / 8.0);
				const double NorthM = static_cast<double>(FineOriginY + CenterJ) * (AcUtil::AcLandblockMeters / 8.0);
				const float HeightM = LocalPosZ / AcUtil::AcToUe;
				const uint8 Type = static_cast<uint8>((Word >> 2) & 0x1fu);

				const float ConiferShare = WoodlandConiferShare(Word, NorthM, HeightM);
				const float Seed = CellHash01(GlobalI, GlobalJ, 53u) * 97.0f;
				const float AngleRad = CellHash01(GlobalI, GlobalJ, 71u) * UE_PI;
				const float SizeRoll = CellHash01(GlobalI, GlobalJ, 89u);
				const float WidthRoll = CellHash01(GlobalI, GlobalJ, 107u);

				// Multi-tree copse dimensions: 36..50 m wide x 13.5..21.5 m tall (scaled by canopy density).
				const float HalfWidthCm = FMath::Lerp(1800.0f, 2500.0f, WidthRoll) * FMath::Lerp(0.86f, 1.06f, Canopy);
				const float HeightCm = FMath::Lerp(1350.0f, 2150.0f, SizeRoll) * FMath::Lerp(0.82f, 1.08f, Canopy);

				const float Affinity = CoverAffinity(Type);
				const float Shelter = Affinity > 0.0f ? WinterShelter(EastM, NorthM) : 0.0f;
				const float Arid = SpringArid(EastM, NorthM);
				const float Open = AcAutumnGround::OpenAt(EastM, NorthM);
				const float SiteCover = AcSeasonSiteCover(Affinity * (1.0f - Shelter), static_cast<float>(NorthM), HeightM);
				const float AutumnExposure = Open * AcAutumnExposure(Arid);
				const FLinearColor CardColor(Canopy, AutumnExposure, RidgeExposure,
					AcSeasonClamp01(SiteCover) * AcSeasonWinterSlopeMean(static_cast<float>(Normal.Z)));

				// Emit 2 crossed vertical strips (90 deg apart), each trimmed to wooded non-cliff ground and
				// draped onto the exact triangulated far-terrain surface so canopies never overhang ridges.
				for (int32 Plane = 0; Plane < 2; ++Plane)
				{
					const float PlaneAngle = AngleRad + static_cast<float>(Plane) * (UE_HALF_PI);
					const FVector Axis(FMath::Cos(PlaneAngle), FMath::Sin(PlaneAngle), 0.0);
					const FVector PlaneNormal(-Axis.Y, Axis.X, 0.0);

					const auto MeasureSideSpan = [&](float Sign) -> float
					{
						const float StepCm = HalfWidthCm / static_cast<float>(SpanProbeSteps);
						float ValidSpan = 0.0f;
						float PrevZ = LocalPosZ;
						bool bTrimmed = false;
						for (int32 Step = 1; Step <= SpanProbeSteps; ++Step)
						{
							const float Dist = StepCm * static_cast<float>(Step);
							const float SampleX = LocalPosX + Sign * static_cast<float>(Axis.X) * Dist;
							const float SampleY = LocalPosY + Sign * static_cast<float>(Axis.Y) * Dist;
							const float SampleI = SampleX / CellStepCm;
							const float SampleJ = -SampleY / CellStepCm;
							float StepZ = PrevZ;
							float StepNormalZ = 0.0f;
							float StepCanopy = 0.0f;
							if (!InAllowedArea(SampleI, SampleJ) ||
								!SampleSurface(SampleI, SampleJ, StepZ, StepNormalZ, StepCanopy) ||
								StepNormalZ < MinSurfaceNormalZ ||
								StepCanopy < MinSpanCanopy ||
								FMath::Abs(StepZ - LocalPosZ) > MaxVerticalReliefCm ||
								FMath::Abs(StepZ - PrevZ) > StepCm * 0.72f)
							{
								bTrimmed = true;
								break;
							}
							ValidSpan = Dist;
							PrevZ = StepZ;
						}
						return bTrimmed ? FMath::Max(0.0f, ValidSpan - TrimmedEdgeInsetCm) : ValidSpan;
					};

					const float LeftSpan = MeasureSideSpan(-1.0f);
					const float RightSpan = MeasureSideSpan(1.0f);
					const float TotalWidthCm = LeftSpan + RightSpan;
					if (TotalWidthCm < MinCardWidthCm)
					{
						continue;
					}

					const float WidthRatio = FMath::Clamp(TotalWidthCm / (2.0f * HalfWidthCm), 0.50f, 1.0f);
					const float PlaneHeightCm = HeightCm * WidthRatio;
					const float TotalSpanCm = PlaneHeightCm + BaseSinkCm;
					const FVector2D Meta(Seed + static_cast<float>(Plane) * 19.37f, ConiferShare);
					const FVector2D HeightInfo(TotalSpanCm, 0.0);

					const int32 BaseVert = Out.Positions.Num();
					for (int32 Col = 0; Col <= StripSegments; ++Col)
					{
						const float U = static_cast<float>(Col) / static_cast<float>(StripSegments);
						const float DistAlongAxis = FMath::Lerp(-LeftSpan, RightSpan, U);
						const float ColX = LocalPosX + static_cast<float>(Axis.X) * DistAlongAxis;
						const float ColY = LocalPosY + static_cast<float>(Axis.Y) * DistAlongAxis;
						const float ColI = ColX / CellStepCm;
						const float ColJ = -ColY / CellStepCm;
						float ColGroundZ = LocalPosZ;
						float UnusedNormalZ = 1.0f;
						float UnusedCanopy = Canopy;
						SampleSurface(ColI, ColJ, ColGroundZ, UnusedNormalZ, UnusedCanopy);

						Out.Positions.Emplace(ColX, ColY, ColGroundZ - BaseSinkCm);
						Out.Positions.Emplace(ColX, ColY, ColGroundZ + PlaneHeightCm);

						Out.Normals.Add(PlaneNormal);
						Out.Normals.Add(PlaneNormal);

						Out.Colors.Add(CardColor);
						Out.Colors.Add(CardColor);

						Out.CardUV.Emplace(U, 0.0);
						Out.CardUV.Emplace(U, 1.0);

						Out.CardMeta.Add(Meta);
						Out.CardMeta.Add(Meta);

						Out.CardHeight.Add(HeightInfo);
						Out.CardHeight.Add(HeightInfo);
					}
					for (int32 Seg = 0; Seg < StripSegments; ++Seg)
					{
						const int32 B0 = BaseVert + Seg * 2;
						const int32 T0 = B0 + 1;
						const int32 B1 = B0 + 2;
						const int32 T1 = B0 + 3;
						Out.Triangles.Append({ B0, B1, T1, B0, T1, T0 });
					}
				}
			}
		}
	}

	/** The drawn blocks among a block and its eight neighbours, as a mask. A card reaches at most two cells past its
	 *  block's lattice (InAllowedArea), so nothing further away changes a block's cards. Off the tile counts as undrawn. */
	static uint16 DrawnAround(uint64 Drawn, int32 LocalX, int32 LocalY)
	{
		uint16 Around = 0;
		for (int32 StepX = -1; StepX <= 1; ++StepX)
		{
			for (int32 StepY = -1; StepY <= 1; ++StepY)
			{
				const int32 X = LocalX + StepX;
				const int32 Y = LocalY + StepY;
				const bool bDrawn = X >= 0 && X < TileBlocks && Y >= 0 && Y < TileBlocks &&
					(Drawn & (1ull << (X * TileBlocks + Y))) != 0;
				Around = static_cast<uint16>((Around << 1) | (bDrawn ? 1 : 0));
			}
		}
		return Around;
	}

	static void AppendForestCards(const FForestCardsMesh& Cards, FForestCardsMesh& Out)
	{
		const int32 FirstVertex = Out.Positions.Num();
		Out.Positions.Append(Cards.Positions);
		Out.Normals.Append(Cards.Normals);
		Out.Colors.Append(Cards.Colors);
		Out.CardUV.Append(Cards.CardUV);
		Out.CardMeta.Append(Cards.CardMeta);
		Out.CardHeight.Append(Cards.CardHeight);
		for (const int32 Index : Cards.Triangles)
		{
			Out.Triangles.Add(FirstVertex + Index);
		}
	}

	void BuildForestCards(int32 TileX, int32 TileY, uint64 Drawn, FVertexWordSampler SampleWord,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter, FForestCardsMesh& Out)
	{
		FForestCardBlocks Blocks;
		BuildForestCards(TileX, TileY, Drawn, SampleWord, CoverAffinity, SpringArid, WinterShelter, Blocks, Out);
	}

	void BuildForestCards(int32 TileX, int32 TileY, uint64 Drawn, FVertexWordSampler SampleWord,
		FCoverAffinity CoverAffinity, FSpringArid SpringArid, FWinterShelter WinterShelter,
		FForestCardBlocks& InOutBlocks, FForestCardsMesh& Out)
	{
		Out.Reset();
		if (Drawn == 0)
		{
			return;
		}
		const FIntPoint TileKey(TileX, TileY);
		if (InOutBlocks.GridTile != TileKey || InOutBlocks.Blocks.IsEmpty())
		{
			InOutBlocks.GridTile = TileKey;
			constexpr int32 CardGridCount = CardGridDim * CardGridDim;
			InOutBlocks.Heights.SetNumUninitialized(CardGridCount, EAllowShrinking::No);
			InOutBlocks.Words.SetNumUninitialized(CardGridCount, EAllowShrinking::No);
			InOutBlocks.Valid.SetNumUninitialized(CardGridCount, EAllowShrinking::No);
			FMemory::Memzero(InOutBlocks.Heights.GetData(), CardGridCount * sizeof(float));
			FMemory::Memzero(InOutBlocks.Words.GetData(), CardGridCount * sizeof(uint16));
			FMemory::Memzero(InOutBlocks.Valid.GetData(), CardGridCount * sizeof(uint8));
			const int32 FineOriginX = TileX * TileBlocks * 8;
			const int32 FineOriginY = TileY * TileBlocks * 8;
			for (int32 GridX = 0; GridX < CardGridDim; ++GridX)
			{
				for (int32 GridY = 0; GridY < CardGridDim; ++GridY)
				{
					const int32 Index = GridX * CardGridDim + GridY;
					InOutBlocks.Valid[Index] = SampleFineGrid(FineOriginX + GridX - CardGridPad,
						FineOriginY + GridY - CardGridPad, SampleWord, InOutBlocks.Heights[Index],
						InOutBlocks.Words[Index]) ? 1 : 0;
				}
			}
			InOutBlocks.Blocks.SetNum(TileBlocks * TileBlocks);
			InOutBlocks.Neighbours.SetNumUninitialized(TileBlocks * TileBlocks, EAllowShrinking::No);
			FMemory::Memzero(InOutBlocks.Neighbours.GetData(), TileBlocks * TileBlocks * sizeof(uint16));
		}
		int32 Vertices = 0;
		int32 Indices = 0;
		for (int32 LocalX = 0; LocalX < TileBlocks; ++LocalX)
		{
			for (int32 LocalY = 0; LocalY < TileBlocks; ++LocalY)
			{
				const int32 Block = LocalX * TileBlocks + LocalY;
				if ((Drawn & (1ull << Block)) == 0)
				{
					continue;
				}
				// A drawn block's own bit is in its mask, so 0 always means not made yet.
				const uint16 Around = DrawnAround(Drawn, LocalX, LocalY);
				FForestCardsMesh& Cards = InOutBlocks.Blocks[Block];
				if (InOutBlocks.Neighbours[Block] != Around)
				{
					Cards.Reset();
					AppendBlockForestCards(TileX, TileY, Drawn, LocalX, LocalY, InOutBlocks, CoverAffinity, SpringArid,
						WinterShelter, Cards);
					InOutBlocks.Neighbours[Block] = Around;
				}
				Vertices += Cards.Positions.Num();
				Indices += Cards.Triangles.Num();
			}
		}
		Out.Positions.Reserve(Vertices);
		Out.Normals.Reserve(Vertices);
		Out.Colors.Reserve(Vertices);
		Out.CardUV.Reserve(Vertices);
		Out.CardMeta.Reserve(Vertices);
		Out.CardHeight.Reserve(Vertices);
		Out.Triangles.Reserve(Indices);
		for (int32 Block = 0; Block < TileBlocks * TileBlocks; ++Block)
		{
			if ((Drawn & (1ull << Block)) != 0)
			{
				AppendForestCards(InOutBlocks.Blocks[Block], Out);
			}
		}
	}
}
