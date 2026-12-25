#include "AcFarTerrainPrefetch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcSpringAridity.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFarTerrainPrefetchTest,
	"Mattekar.Streaming.FarTerrain.PreparedTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFarTerrainPrefetchTest::RunTest(const FString&)
{
	using namespace AcFarTerrainMesh;
	// Hills with every terrain type, and climate fields that change from block to block.
	const auto SampleWord = [](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint16& OutWord)
	{
		const int32 X = static_cast<int32>((Word >> 8) & 0xFF) * 8 + VertexX;
		const int32 Y = static_cast<int32>(Word & 0xFF) * 8 + VertexY;
		OutHeightCm = static_cast<float>(1000.0 + 900.0 * FMath::Sin(X * 0.31) * FMath::Cos(Y * 0.23));
		OutWord = static_cast<uint16>(((X / 5 + Y / 3) % 32) << 2);
		return true;
	};
	const auto SampleType = [&SampleWord](uint32 Word, int32 VertexX, int32 VertexY, float& OutHeightCm, uint8& OutType)
	{
		uint16 TerrainWord = 0;
		SampleWord(Word, VertexX, VertexY, OutHeightCm, TerrainWord);
		OutType = static_cast<uint8>((TerrainWord >> 2) & 0x1f);
		return true;
	};
	const auto AridityBlock = [](int32 X, int32 Y) { return ((X * 7 + Y * 3) % 11) / 10.0f; };
	const auto ShelterBlock = [](int32 X, int32 Y) { return ((X * 5 + Y * 9) % 13) / 12.0f; };
	const auto Aridity = [&AridityBlock](double AcXM, double AcYM) { return AcSpringAridity::Sample(AcXM, AcYM, AridityBlock); };
	const auto Shelter = [&ShelterBlock](double AcXM, double AcYM) { return AcSpringAridity::Sample(AcXM, AcYM, ShelterBlock); };
	const auto Cover = [](uint8 Type) { return AcSeasonTerrainCover::Winter(Type); };

	FAcFarTileInputs Inputs;
	Inputs.CopyFrom(FIntPoint(12, 12), SampleWord, AridityBlock, ShelterBlock);
	const FBlockRect Window = FBlockRect::Around(100, 100, 2);
	const uint64 Expected = DrawnBlocks(12, 12, Window, FBlockRect::Around(100, 100, 12));
	const TSharedPtr<FAcPreparedFarTile> Prepared = FAcFarTerrainPrefetch::Build(Inputs, Expected, true);
	if (!TestTrue(TEXT("a tile is prepared with its sources and maps"), Prepared && Prepared->Sources && Prepared->bHasMaps))
	{
		return false;
	}

	FTileGround Ground;
	BuildTileGround(12, 12, SampleType, Cover, Aridity, Shelter, Ground);
	FTileMaps Maps;
	BuildTileMaps(12, 12, SampleWord, Maps);
	TestTrue(TEXT("its maps are the ones the game thread bakes"), !Maps.AlbedoFeaturePixels.IsEmpty() &&
		Prepared->Maps.AlbedoFeaturePixels == Maps.AlbedoFeaturePixels &&
		Prepared->Maps.NormalCanopyPixels == Maps.NormalCanopyPixels);

	// The blocks it was prepared for, then others: the player crossed a different edge than expected.
	for (const uint64 Drawn : {Expected, Expected ^ 0xFFull, ~0ull})
	{
		FTileMesh Direct;
		FTileMesh FromPrepared;
		BuildTileFaces(12, 12, Drawn, Window, Ground, Direct);
		BuildTileFaces(12, 12, Drawn, Window, Prepared->Sources->Ground, FromPrepared);
		TestTrue(TEXT("its ground is the one the game thread builds"), !Direct.Triangles.IsEmpty() &&
			FromPrepared.Triangles == Direct.Triangles && FromPrepared.Positions == Direct.Positions &&
			FromPrepared.Normals == Direct.Normals && FromPrepared.Colors == Direct.Colors &&
			FromPrepared.SpringMeadow == Direct.SpringMeadow && FromPrepared.AutumnMeadow == Direct.AutumnMeadow &&
			FromPrepared.WaterMask == Direct.WaterMask && FromPrepared.TileUV == Direct.TileUV);
		FForestCardBlocks FreshBlocks;
		FForestCardsMesh DirectCards;
		FForestCardsMesh PreparedCards;
		BuildForestCards(12, 12, Drawn, SampleWord, Cover, Aridity, Shelter, FreshBlocks, DirectCards);
		BuildForestCards(12, 12, Drawn, SampleWord, Cover, Aridity, Shelter, Prepared->Sources->Cards, PreparedCards);
		TestTrue(TEXT("its forest cards are the ones the game thread builds"), !DirectCards.Triangles.IsEmpty() &&
			PreparedCards.Triangles == DirectCards.Triangles && PreparedCards.Positions == DirectCards.Positions &&
			PreparedCards.Colors == DirectCards.Colors && PreparedCards.CardUV == DirectCards.CardUV &&
			PreparedCards.CardHeight == DirectCards.CardHeight);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
