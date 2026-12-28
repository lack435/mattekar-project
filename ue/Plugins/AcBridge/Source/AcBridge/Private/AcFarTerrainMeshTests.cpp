#include "AcFarTerrainMesh.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Util/AcFrameMath.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFarTerrainMeshTest,
	"Mattekar.Streaming.FarTerrain.TileMesh",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFarTerrainMeshTest::RunTest(const FString&)
{
	using namespace AcFarTerrainMesh;
	// A height field over absolute AC metres, so any tile's vertex can be checked against it; type by block.
	const auto HeightCm = [](double AcX, double AcY) { return static_cast<float>(1000.0 + AcX * 2.0 + AcY * 0.5); };
	TSet<uint32> Missing;
	const auto Sample = [&](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)
	{
		if (Missing.Contains(Word))
		{
			return false;
		}
		const double AcX = ((Word >> 8) & 0xFF) * AcUtil::AcLandblockMeters + VertexX * 24.0;
		const double AcY = (Word & 0xFF) * AcUtil::AcLandblockMeters + VertexY * 24.0;
		OutHeightCm = HeightCm(AcX, AcY);
		OutType = static_cast<uint8>(Word & 0x0F);
		return true;
	};
	const auto NoCover = [](uint8) { return 0.0f; };

	// The player at block (100, 100): window radius 2, far radius 12. Tile (12, 12) holds blocks 96..103.
	const FBlockRect Window = FBlockRect::Around(100, 100, 2);
	const FBlockRect Far = FBlockRect::Around(100, 100, 12);
	const uint64 Drawn = DrawnBlocks(12, 12, Window, Far);
	TestFalse(TEXT("a window block is not drawn"), (Drawn & (1ull << (4 * TileBlocks + 4))) != 0);
	TestTrue(TEXT("a block outside the window is"), (Drawn & (1ull << (0 * TileBlocks + 0))) != 0);
	TestEqual(TEXT("the tile draws all but the window's 5x5 inside it"), FMath::CountBits(Drawn), 64 - 25);
	TestEqual(TEXT("a tile past the far square draws nothing"), DrawnBlocks(20, 12, Window, Far), 0ull);
	TestEqual(TEXT("off the world's grid nothing is drawn"),
		DrawnBlocks(-1, 0, FBlockRect::Around(0, 0, 2), FBlockRect::Around(0, 0, 12)), 0ull);

	{
		// Behind character select: two places at once, their windows 6 blocks apart in one tile.
		const FFarView Here{Window, Far};
		const FFarView There{FBlockRect::Around(102, 97, 1), FBlockRect::Around(102, 97, 12)};
		const auto Everywhere = [](uint32) { return true; };
		TestEqual(TEXT("one place draws what the player's window does"), DrawnBlocks(12, 12, MakeArrayView(&Here, 1), Everywhere), Drawn);
		const FFarView Both[] = {Here, There};
		TestEqual(TEXT("a block in either window is left out"), DrawnBlocks(12, 12, Both, Everywhere),
			Drawn & DrawnBlocks(12, 12, There.Window, There.Far));
		TestEqual(TEXT("until it is realized"), DrawnBlocks(12, 12, Both, [](uint32) { return false; }), ~0ull);
	}

	FTileMesh Mesh;
	BuildTile(12, 12, Drawn, Window, Sample, NoCover, Mesh);
	// SamplesPerBlock^2 * 2 triangles per drawn block (32 triangles at SamplesPerBlock = 4). The window (98..102
	// square) lies inside the tile, so each of its four sides hangs 5 blocks x SamplesPerBlock segments of skirt
	// from the blocks beside it, 4 triangles a segment (both faces).
	const int32 TrisPerBlock = SamplesPerBlock * SamplesPerBlock * 2;
	const int32 GroundTriangles = (64 - 25) * TrisPerBlock;
	const int32 SkirtTriangles = 4 * 5 * SamplesPerBlock * 4;
	TestEqual(TEXT("ground and skirt triangles"), Mesh.Triangles.Num() / 3, GroundTriangles + SkirtTriangles);
	if (!TestEqual(TEXT("spring data reaches every skirt vertex"), Mesh.SpringMeadow.Num(), Mesh.Positions.Num()) ||
		!TestEqual(TEXT("autumn data reaches every skirt vertex"), Mesh.AutumnMeadow.Num(), Mesh.Positions.Num()) ||
		!TestEqual(TEXT("water mask reaches every skirt vertex"), Mesh.WaterMask.Num(), Mesh.Positions.Num()) ||
		!TestEqual(TEXT("tile UV reaches every skirt vertex"), Mesh.TileUV.Num(), Mesh.Positions.Num()))
	{
		return false;
	}
	TestEqual(TEXT("land vertices stay out of the water mask"), Mesh.WaterMask[0].X, 0.0);
	{
		const auto DeepSea = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
		{
			OutHeightCm = 0.0f;
			OutType = 20; // WaterDeepSea
			return true;
		};
		FTileMesh SeaMesh;
		BuildTile(12, 12, Drawn, Window, DeepSea, NoCover, SeaMesh);
		TestEqual(TEXT("deep sea vertices set water mask"), SeaMesh.WaterMask[0].X, 1.0);
		TestEqual(TEXT("deep sea vertices set sea mask"), SeaMesh.WaterMask[0].Y, 1.0);
		const auto FreshWater = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
		{
			OutHeightCm = 0.0f;
			OutType = 16; // WaterRunning
			return true;
		};
		FTileMesh RiverMesh;
		BuildTile(12, 12, Drawn, Window, FreshWater, NoCover, RiverMesh);
		TestEqual(TEXT("freshwater vertices set water mask"), RiverMesh.WaterMask[0].X, 1.0);
		TestEqual(TEXT("freshwater vertices clear sea mask"), RiverMesh.WaterMask[0].Y, 0.0);
	}
	TestEqual(TEXT("grassland grows even with no winter cover"), Mesh.SpringMeadow[SamplesPerBlock].X, 1.0);
	TestEqual(TEXT("the marsh stays out of the meadow"), Mesh.SpringMeadow[4 * SamplesPerBlock].X, 0.0);
	TestEqual(TEXT("autumn leaves the marsh alone"), Mesh.AutumnMeadow[4 * SamplesPerBlock].X, 0.0);
	// Ground triangles use grid vertices only; a skirt adds its own lower ones.
	int32 Ground = 0;
	bool bAllUp = true;
	for (int32 Triangle = 0; Triangle < Mesh.Triangles.Num() / 3; ++Triangle)
	{
		const int32 IA = Mesh.Triangles[Triangle * 3];
		const int32 IB = Mesh.Triangles[Triangle * 3 + 1];
		const int32 IC = Mesh.Triangles[Triangle * 3 + 2];
		if (FMath::Max3(IA, IB, IC) >= TileVerts * TileVerts)
		{
			continue;
		}
		++Ground;
		// UE's front face: the product points away from a viewer above (its left-handed axes).
		bAllUp &= FVector::CrossProduct(Mesh.Positions[IB] - Mesh.Positions[IA], Mesh.Positions[IC] - Mesh.Positions[IA]).Z < 0.0;
	}
	TestEqual(TEXT("ground triangles match block count"), Ground, GroundTriangles);
	TestTrue(TEXT("ground triangles face a viewer above them"), bAllUp);
	// Grid vertex (I, J) of tile (12, 12) lies on exact StepM = 192 / SamplesPerBlock metres spacing.
	constexpr double StepM = AcUtil::AcLandblockMeters / SamplesPerBlock;
	const FVector Corner = Mesh.Positions[3 * TileVerts + 5];
	TestEqual(TEXT("a vertex lies on its AC position"), Corner.X, 3.0 * StepM * AcUtil::AcToUe);
	TestEqual(TEXT("UE y runs against AC y"), Corner.Y, -5.0 * StepM * AcUtil::AcToUe);
	TestEqual(TEXT("at the authored height"), static_cast<float>(Corner.Z),
		HeightCm(96 * 192.0 + 3.0 * StepM, 96 * 192.0 + 5.0 * StepM), 0.01f);

	// The next tile east starts where this one ends, at the same height.
	FTileMesh East;
	BuildTile(13, 12, DrawnBlocks(13, 12, Window, Far), Window, Sample, NoCover, East);
	const FVector EdgeHere = Mesh.Positions[(TileVerts - 1) * TileVerts + 2] +
		FVector(12 * TileBlocks * 19200.0, 0.0, 0.0);
	const FVector EdgeThere = East.Positions[0 * TileVerts + 2] + FVector(13 * TileBlocks * 19200.0, 0.0, 0.0);
	TestTrue(TEXT("neighbouring tiles share their edge"), EdgeHere.Equals(EdgeThere, 0.01));
	TestTrue(TEXT("spring growth matches at the tile boundary"),
		Mesh.SpringMeadow[(TileVerts - 1) * TileVerts + 2].Equals(East.SpringMeadow[2]));

	const auto Lowland = [](uint32, int32, int32, float& OutHeightCm, uint8& OutType)
	{
		OutHeightCm = 2000.0f;
		OutType = 1;
		return true;
	};
	FTileMesh Valley;
	BuildTile(12, 12, Drawn, Window, Lowland, NoCover, Valley);
	TestTrue(TEXT("growth on the high slope trails the valley at the same latitude"),
		Mesh.SpringMeadow[SamplesPerBlock].Y < Valley.SpringMeadow[SamplesPerBlock].Y);
	TestTrue(TEXT("the high slope turns ahead of the valley"),
		Mesh.AutumnMeadow[SamplesPerBlock].Y > Valley.AutumnMeadow[SamplesPerBlock].Y);
	TestEqual(TEXT("the southern valley turns without snow affinity"), Valley.AutumnMeadow[0].X, 1.0);

	// Force grass across the protected desert basin, including its shared east edge.
	FTileMesh Study;
	BuildTile(4, 3, ~0ull, FBlockRect{}, Lowland, NoCover, Study);
	const int32 EastEdge = 3 * SamplesPerBlock * TileVerts + 5 * SamplesPerBlock;
	TestEqual(TEXT("the last desert vertex keeps its colour"), Study.AutumnMeadow[EastEdge].X, 0.0);
	TestEqual(TEXT("colour eases back outside the basin"), Study.AutumnMeadow[EastEdge + TileVerts].X,
		1.0 / static_cast<double>(SamplesPerBlock));
	TestEqual(TEXT("colour reaches half outside the basin at half a block"),
		Study.AutumnMeadow[EastEdge + (SamplesPerBlock / 2) * TileVerts].X, 0.5);

	// Residency-aware cutout keeps far terrain drawn under unrealized window blocks until they realize (#8816).
	const uint64 DrawnWithUnrealized = DrawnBlocks(12, 12, Window, Far, [](uint32 Word)
	{
		return Word != ((100u << 8) | 100u);
	});
	TestTrue(TEXT("unrealized window block stays drawn in far terrain"),
		(DrawnWithUnrealized & (1ull << (4 * TileBlocks + 4))) != 0);
	TestEqual(TEXT("one unrealized block adds exactly one bit"), FMath::CountBits(DrawnWithUnrealized), 64 - 24);

	// 24 m tile map baking: normals, canopy, valley cavity, road tint, and water/sea mask (#8816).
	{
		const auto SampleWord = [&](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
		{
			const int32 Bx = static_cast<int32>((Word >> 8) & 0xFF);
			const int32 By = static_cast<int32>(Word & 0xFF);
			const int32 Fx = Bx * 8 + VertexX;
			const int32 Fy = By * 8 + VertexY;
			// Create a ridge along Fx == 12*64 + 16 and a valley along Fx == 12*64 + 40.
			const int32 LocalX = Fx - 12 * 64;
			const float Ridge = (LocalX == 16) ? 2000.0f : 0.0f;
			const float Dip = (LocalX == 40) ? -2000.0f : 0.0f;
			OutHeightCm = 1000.0f + Ridge + Dip;
			if (LocalX == 8 && (Fy - 12 * 64) == 8)
			{
				OutWord = static_cast<uint16>((21u << 2)); // ForestFloor
			}
			else if (LocalX == 24 && (Fy - 12 * 64) == 8)
			{
				OutWord = static_cast<uint16>((16u << 2)); // WaterRunning
			}
			else if (LocalX == 32 && (Fy - 12 * 64) == 8)
			{
				OutWord = static_cast<uint16>((20u << 2)); // WaterDeepSea
			}
			else if (LocalX == 48 && (Fy - 12 * 64) == 8)
			{
				OutWord = static_cast<uint16>((1u << 2) | 1u); // Grassland + road bit
			}
			else
			{
				OutWord = static_cast<uint16>(1u << 2); // Grassland
			}
			return true;
		};
		FTileMaps Maps;
		BuildTileMaps(12, 12, SampleWord, Maps);
		if (TestEqual(TEXT("normal/canopy map size is 65x65"), Maps.NormalCanopyPixels.Num(), MapResolution * MapResolution) &&
			TestEqual(TEXT("albedo/feature map size is 65x65"), Maps.AlbedoFeaturePixels.Num(), MapResolution * MapResolution))
		{
			const int32 Row = 8 * MapResolution;
			TestTrue(TEXT("forest floor encodes dense canopy"), Maps.NormalCanopyPixels[Row + 8].B > 220);
			TestEqual(TEXT("freshwater encodes 128 in feature alpha"), Maps.AlbedoFeaturePixels[Row + 24].A, static_cast<uint8>(128));
			TestEqual(TEXT("deep sea encodes 255 in feature alpha"), Maps.AlbedoFeaturePixels[Row + 32].A, static_cast<uint8>(255));
			TestEqual(TEXT("road cell clears canopy"), Maps.NormalCanopyPixels[Row + 48].B, static_cast<uint8>(0));
			TestTrue(TEXT("ridge encodes higher cavity than valley"),
				Maps.NormalCanopyPixels[Row + 16].A > Maps.NormalCanopyPixels[Row + 40].A + 80);
			// Neighboring east tile edge matches texel-for-texel.
			FTileMaps EastMaps;
			BuildTileMaps(13, 12, SampleWord, EastMaps);
			TestEqual(TEXT("normal/canopy matches across east tile edge"),
				Maps.NormalCanopyPixels[Row + (MapResolution - 1)], EastMaps.NormalCanopyPixels[Row + 0]);
		}
	}

	// Up close, the ash of the blocks a tile stands in for has another colour (#9798).
	{
		const FColor MapAsh = FLinearColor(TypeColor(26)).ToFColor(true);
		const FColor Sea(MapAsh.R, MapAsh.G, MapAsh.B, 255);
		TArray<FColor> Pixels;
		Pixels.Init(FColor(MapAsh.R, MapAsh.G, MapAsh.B, 0), MapResolution * MapResolution);
		const auto At = [&Pixels](int32 I, int32 J) -> FColor& { return Pixels[J * MapResolution + I]; };
		At(12, 20) = Sea;
		At(13, 20) = FColor(1, 2, 3, 0);
		const FColor Ash = At(0, 0);
		PaintAshAsNear(0, Pixels);
		TestEqual(TEXT("a tile that stands in for nothing keeps the map's colours"), At(12, 19), Ash);
		// The block at (1, 2): vertices 8..16 by 16..24.
		PaintAshAsNear(1ull << (1 * TileBlocks + 2), Pixels);
		TestTrue(TEXT("its ash changes, up to the edge"), At(12, 19) != Ash && At(8, 16) == At(12, 19) && At(16, 24) == At(12, 19));
		TestTrue(TEXT("the blocks beside it keep theirs"), At(7, 20) == Ash && At(17, 20) == Ash && At(12, 15) == Ash && At(12, 25) == Ash);
		TestTrue(TEXT("so does everything that is not ash"), At(12, 20) == Sea && At(13, 20) == FColor(1, 2, 3, 0));
	}

	// Distant forest ridge silhouette cards (#8998): emitted on wooded hills, skipped on water/roads/cliffs.
	{
		const auto SampleWooded = [](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
		{
			const int32 Bx = static_cast<int32>((Word >> 8) & 0xFF);
			const int32 By = static_cast<int32>(Word & 0xFF);
			const int32 Fx = Bx * 8 + VertexX;
			const int32 Fy = By * 8 + VertexY;
			// Gentle rolling hill (slope well below cliff threshold).
			OutHeightCm = 4500.0f + FMath::Sin(static_cast<float>(Fx) * 0.18f) * 1200.0f
				+ FMath::Cos(static_cast<float>(Fy) * 0.18f) * 900.0f;
			// Dense fir on northern half, broadleaf on southern half.
			OutWord = (By >= 100)
				? static_cast<uint16>((1u << 2) | (11u << 11))
				: static_cast<uint16>((1u << 2) | (3u << 11));
			return true;
		};
		const auto NoneZero = [](double, double) { return 0.0f; };
		FForestCardsMesh Cards;
		BuildForestCards(12, 12, Drawn, SampleWooded, NoCover, NoneZero, NoneZero, Cards);
		TestTrue(TEXT("wooded tile emits crossed forest ridge silhouette cards"),
			Cards.Triangles.Num() > 0 && (Cards.Triangles.Num() % 12) == 0);
		TestEqual(TEXT("forest card UV arrays match position count"), Cards.CardUV.Num(), Cards.Positions.Num());
		TestEqual(TEXT("forest card metadata matches position count"), Cards.CardMeta.Num(), Cards.Positions.Num());
		TestEqual(TEXT("forest card height metadata matches position count"), Cards.CardHeight.Num(), Cards.Positions.Num());
		TestTrue(TEXT("dense fir scenery slot yields high conifer share"),
			WoodlandConiferShare(static_cast<uint16>((1u << 2) | (11u << 11)), 30000.0, 50.0f) > 0.85f);
		TestTrue(TEXT("lowland broadleaf scenery slot yields low conifer share"),
			WoodlandConiferShare(static_cast<uint16>((1u << 2) | (3u << 11)), 12000.0, 20.0f) < 0.25f);

		// Open sea tile must emit zero forest cards.
		const auto SampleSea = [](uint32, int32, int32, float& OutHeightCm, uint16& OutWord)
		{
			OutHeightCm = 0.0f;
			OutWord = static_cast<uint16>(20u << 2); // WaterDeepSea
			return true;
		};
		FForestCardsMesh SeaCards;
		BuildForestCards(12, 12, Drawn, SampleSea, NoCover, NoneZero, NoneZero, SeaCards);
		TestTrue(TEXT("open sea tile emits zero forest cards"), SeaCards.Triangles.IsEmpty() && SeaCards.Positions.IsEmpty());

		// Steep wooded hilltop peaks: every emitted bottom vertex must stay rooted below the local peak
		// surface rather than jutting horizontally out over sheer cliff drop-offs.
		const auto PeakHeightAt = [](int32 LocalFx, int32 LocalFy) -> float
		{
			const float Dx = static_cast<float>(LocalFx - 11);
			const float Dy = static_cast<float>(LocalFy - 11);
			const float Dist = FMath::Max(FMath::Abs(Dx), FMath::Abs(Dy));
			if (Dist <= 1.0f)
			{
				return 12000.0f; // 48 m wide wooded summit cap
			}
			return FMath::Max(0.0f, 12000.0f - (Dist - 1.0f) * 4500.0f); // ~62 deg cliff flanks
		};
		const auto SampleSharpPeak = [&](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
		{
			const int32 Bx = static_cast<int32>((Word >> 8) & 0xFF);
			const int32 By = static_cast<int32>(Word & 0xFF);
			const int32 LocalFx = Bx * 8 + VertexX - 12 * 64;
			const int32 LocalFy = By * 8 + VertexY - 12 * 64;
			OutHeightCm = PeakHeightAt(LocalFx, LocalFy);
			OutWord = static_cast<uint16>((1u << 2) | (11u << 11)); // dense conifer woodland everywhere
			return true;
		};
		FForestCardsMesh PeakCards;
		const uint64 OnePeakBlock = 1ull << (1 * TileBlocks + 1);
		BuildForestCards(12, 12, OnePeakBlock, SampleSharpPeak, NoCover, NoneZero, NoneZero, PeakCards);
		bool bAnyFloatingVertex = false;
		constexpr float CellCm = 2400.0f;
		for (int32 VIdx = 0; VIdx < PeakCards.Positions.Num(); ++VIdx)
		{
			if (PeakCards.CardUV[VIdx].Y > 0.5)
			{
				continue;
			}
			const float GridI = static_cast<float>(PeakCards.Positions[VIdx].X) / CellCm;
			const float GridJ = static_cast<float>(-PeakCards.Positions[VIdx].Y) / CellCm;
			const int32 I0 = FMath::FloorToInt(GridI);
			const int32 J0 = FMath::FloorToInt(GridJ);
			const float CellMaxH = FMath::Max(
				FMath::Max(PeakHeightAt(I0, J0), PeakHeightAt(I0 + 1, J0)),
				FMath::Max(PeakHeightAt(I0, J0 + 1), PeakHeightAt(I0 + 1, J0 + 1)));
			const float CellMinH = FMath::Min(
				FMath::Min(PeakHeightAt(I0, J0), PeakHeightAt(I0 + 1, J0)),
				FMath::Min(PeakHeightAt(I0, J0 + 1), PeakHeightAt(I0 + 1, J0 + 1)));
			if (PeakCards.Positions[VIdx].Z > CellMaxH || (CellMaxH - CellMinH) > 3500.0f)
			{
				bAnyFloatingVertex = true;
				break;
			}
		}
		TestFalse(TEXT("sharp wooded peak emits no forest card vertices overhanging sheer cliff flanks"), bAnyFloatingVertex);
	}

	// #9385: a tile kept while the window's blocks stream in one by one draws what a tile built afresh does.
	{
		const auto SampleHills = [](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
		{
			const float GridX = static_cast<float>(((Word >> 8) & 0xFF) * 8 + VertexX);
			const float GridY = static_cast<float>((Word & 0xFF) * 8 + VertexY);
			OutHeightCm = 4500.0f + FMath::Sin(GridX * 0.18f) * 1200.0f + FMath::Cos(GridY * 0.18f) * 900.0f;
			OutWord = static_cast<uint16>((1u << 2) | (11u << 11));
			return true;
		};
		const auto SampleHillTypes = [&SampleHills](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)
		{
			uint16 TerrainWord = 0;
			const bool bFound = SampleHills(Word, VertexX, VertexY, OutHeightCm, TerrainWord);
			OutType = static_cast<uint8>((TerrainWord >> 2) & 0x1f);
			return bFound;
		};
		const auto Zero = [](double, double) { return 0.0f; };
		FTileGround KeptGround;
		BuildTileGround(12, 12, SampleHillTypes, NoCover, Zero, Zero, KeptGround);
		FForestCardBlocks KeptCards;
		bool bSameTile = true;
		bool bSameCards = true;
		uint64 Streaming = ~0ull;
		// One block goes, one beside it, one comes back, one on the tile's edge, one away from the others.
		for (const int32 Toggled : {-1, 4 * TileBlocks + 4, 4 * TileBlocks + 5, 4 * TileBlocks + 4, 0, 6 * TileBlocks + 1})
		{
			if (Toggled >= 0) { Streaming ^= 1ull << Toggled; }
			FTileMesh Kept;
			FTileMesh Fresh;
			BuildTileFaces(12, 12, Streaming, Window, KeptGround, Kept);
			BuildTile(12, 12, Streaming, Window, SampleHillTypes, NoCover, Fresh);
			bSameTile &= !Fresh.Triangles.IsEmpty() && Kept.Triangles == Fresh.Triangles && Kept.Positions == Fresh.Positions &&
				Kept.Normals == Fresh.Normals && Kept.Colors == Fresh.Colors;
			FForestCardsMesh CardsKept;
			FForestCardsMesh CardsFresh;
			BuildForestCards(12, 12, Streaming, SampleHills, NoCover, Zero, Zero, KeptCards, CardsKept);
			BuildForestCards(12, 12, Streaming, SampleHills, NoCover, Zero, Zero, CardsFresh);
			bSameCards &= !CardsFresh.Triangles.IsEmpty() && CardsKept.Triangles == CardsFresh.Triangles &&
				CardsKept.Positions == CardsFresh.Positions && CardsKept.Colors == CardsFresh.Colors &&
				CardsKept.CardUV == CardsFresh.CardUV && CardsKept.CardHeight == CardsFresh.CardHeight;
		}
		TestTrue(TEXT("a kept tile redraws as a fresh one"), bSameTile);
		TestTrue(TEXT("a kept tile's forest cards redraw as fresh ones"), bSameCards);
	}

	// A landblock without terrain draws nothing; a tile with none draws nothing at all.
	Missing.Add((97u << 8) | 96u);
	BuildTile(12, 12, Drawn, Window, Sample, NoCover, Mesh);
	TestEqual(TEXT("a missing landblock drops its triangles"), Mesh.Triangles.Num() / 3,
		GroundTriangles + SkirtTriangles - TrisPerBlock);
	Missing.Reset();
	for (int32 X = 0; X < 0x100; ++X)
	{
		for (int32 Y = 152; Y < 168; ++Y)
		{
			Missing.Add((static_cast<uint32>(X) << 8) | static_cast<uint32>(Y));
		}
	}
	BuildTile(12, 20, DrawnBlocks(12, 20, FBlockRect::Around(100, 160, 2), FBlockRect::Around(100, 160, 12)),
		FBlockRect::Around(100, 160, 2), Sample, NoCover, Mesh);
	TestTrue(TEXT("no terrain, no mesh"), Mesh.Triangles.IsEmpty() && Mesh.Positions.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFarTerrainScratchReuseTest,
	"Mattekar.Streaming.FarTerrain.ScratchReuse",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFarTerrainScratchReuseTest::RunTest(const FString&)
{
	using namespace AcFarTerrainMesh;
	const auto SampleHills = [](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
	{
		const float GridX = static_cast<float>(((Word >> 8) & 0xFF) * 8 + VertexX);
		const float GridY = static_cast<float>((Word & 0xFF) * 8 + VertexY);
		OutHeightCm = 4500.0f + FMath::Sin(GridX * 0.18f) * 1200.0f + FMath::Cos(GridY * 0.18f) * 900.0f;
		OutWord = static_cast<uint16>((1u << 2) | (11u << 11));
		return true;
	};
	const auto SampleHillTypes = [&SampleHills](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)
	{
		uint16 TerrainWord = 0;
		const bool bFound = SampleHills(Word, VertexX, VertexY, OutHeightCm, TerrainWord);
		OutType = static_cast<uint8>((TerrainWord >> 2) & 0x1f);
		return bFound;
	};
	const auto NoCover = [](uint8) { return 0.0f; };
	const auto Zero = [](double, double) { return 0.0f; };
	const FBlockRect Window = FBlockRect::Around(100, 100, 2);
	const FBlockRect Far = FBlockRect::Around(100, 100, 12);

	FBuildScratch SharedScratch;
	bool bSameAcrossTiles = true;
	for (const FIntPoint TileCoord : {FIntPoint(12, 12), FIntPoint(13, 12), FIntPoint(12, 13)})
	{
		const uint64 Drawn = DrawnBlocks(TileCoord.X, TileCoord.Y, Window, Far);
		BuildTileGround(TileCoord.X, TileCoord.Y, SampleHillTypes, NoCover, Zero, Zero, SharedScratch.NonNearGround, SharedScratch);
		BuildTileFaces(TileCoord.X, TileCoord.Y, Drawn, Window, SharedScratch.NonNearGround, SharedScratch.Mesh);
		FTileMesh FreshTile;
		BuildTile(TileCoord.X, TileCoord.Y, Drawn, Window, SampleHillTypes, NoCover, FreshTile);
		bSameAcrossTiles &= SharedScratch.Mesh.Positions == FreshTile.Positions &&
			SharedScratch.Mesh.Normals == FreshTile.Normals &&
			SharedScratch.Mesh.Colors == FreshTile.Colors &&
			SharedScratch.Mesh.SpringMeadow == FreshTile.SpringMeadow &&
			SharedScratch.Mesh.AutumnMeadow == FreshTile.AutumnMeadow &&
			SharedScratch.Mesh.WaterMask == FreshTile.WaterMask &&
			SharedScratch.Mesh.TileUV == FreshTile.TileUV &&
			SharedScratch.Mesh.Triangles == FreshTile.Triangles;

		BuildTileMaps(TileCoord.X, TileCoord.Y, SampleHills, SharedScratch.Maps, SharedScratch);
		FTileMaps FreshMaps;
		BuildTileMaps(TileCoord.X, TileCoord.Y, SampleHills, FreshMaps);
		bSameAcrossTiles &= SharedScratch.Maps.NormalCanopyPixels == FreshMaps.NormalCanopyPixels &&
			SharedScratch.Maps.AlbedoFeaturePixels == FreshMaps.AlbedoFeaturePixels;

		BuildForestCards(TileCoord.X, TileCoord.Y, Drawn, SampleHills, NoCover, Zero, Zero,
			SharedScratch.NonNearCardsBlocks, SharedScratch.Cards);
		FForestCardsMesh FreshCards;
		BuildForestCards(TileCoord.X, TileCoord.Y, Drawn, SampleHills, NoCover, Zero, Zero, FreshCards);
		bSameAcrossTiles &= SharedScratch.Cards.Positions == FreshCards.Positions &&
			SharedScratch.Cards.Normals == FreshCards.Normals &&
			SharedScratch.Cards.Colors == FreshCards.Colors &&
			SharedScratch.Cards.CardUV == FreshCards.CardUV &&
			SharedScratch.Cards.CardMeta == FreshCards.CardMeta &&
			SharedScratch.Cards.CardHeight == FreshCards.CardHeight &&
			SharedScratch.Cards.Triangles == FreshCards.Triangles;
	}
	TestTrue(TEXT("reused far-terrain scratch matches fresh builds across distinct tiles"), bSameAcrossTiles);

	// Invalidating cached non-near forest card blocks forces a full rebuild for the same tile after a terrain revision.
	const FIntPoint SameTile(12, 13);
	const uint64 SameDrawn = DrawnBlocks(SameTile.X, SameTile.Y, Window, Far);
	const TArray<FVector> OldCardPositions = SharedScratch.Cards.Positions;
	const auto SampleRaisedHills = [&SampleHills](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
	{
		const bool bFound = SampleHills(Word, VertexX, VertexY, OutHeightCm, OutWord);
		OutHeightCm += 500.0f;
		return bFound;
	};
	SharedScratch.NonNearCardsBlocks.Invalidate();
	BuildForestCards(SameTile.X, SameTile.Y, SameDrawn, SampleRaisedHills, NoCover, Zero, Zero,
		SharedScratch.NonNearCardsBlocks, SharedScratch.Cards);
	FForestCardsMesh FreshRaisedCards;
	BuildForestCards(SameTile.X, SameTile.Y, SameDrawn, SampleRaisedHills, NoCover, Zero, Zero, FreshRaisedCards);
	TestTrue(TEXT("invalidating forest card scratch rebuilds same tile for a new terrain revision"),
		!SharedScratch.Cards.Positions.IsEmpty() &&
		SharedScratch.Cards.Positions != OldCardPositions &&
		SharedScratch.Cards.Positions == FreshRaisedCards.Positions &&
		SharedScratch.Cards.Triangles == FreshRaisedCards.Triangles);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
