#include "MattekarMapRuntime.h"
#include "MattekarMapRuntimeProof.h"
#include "MattekarMapRuntimeShared.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarMapRuntimeTest,
	"Mattekar.Map.P2Runtime",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarMapRuntimeTest::RunTest(const FString&)
{
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT(".."), TEXT("tests"), TEXT("fixtures"), TEXT("map")));
	const FString PackPath = FPaths::Combine(Fixture, TEXT("synthetic.acmap"));
	const FString IdentityPath = FPaths::Combine(Fixture, TEXT("synthetic.identity.json"));
	FString Error;
	bool bUnsupported = false;
	TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Pack =
		FMattekarMapPack::Load(PackPath, IdentityPath, Error, bUnsupported);
	TestTrue(TEXT("synthetic pair loads"), Pack.IsValid());
	TestFalse(TEXT("synthetic format is supported"), bUnsupported);
	TestEqual(TEXT("load diagnostic"), Error, FString());
	if (!Pack)
	{
		return false;
	}
	TestEqual(TEXT("format"), Pack->GetFormat(), 2);
	TestEqual(TEXT("landblocks"), Pack->GetLandblockCount(), 4);
	const TSharedPtr<FMattekarMapPack, ESPMode::ThreadSafe> Swapped =
		FMattekarMapPack::Load(PackPath, IdentityPath, Error, bUnsupported, nullptr, FString::ChrN(64, TEXT('0')));
	TestFalse(TEXT("an otherwise valid map pair cannot replace the selected generation"), Swapped.IsValid());

	for (int32 Level = 0; Level <= 8; ++Level)
	{
		TArray<FColor> Pixels;
		Error.Reset();
		TestTrue(*FString::Printf(TEXT("zoom %d renders"), Level),
			Pack->RenderTile({Level, 0, 0}, Pixels, Error));
		TestEqual(*FString::Printf(TEXT("zoom %d bounded output"), Level),
			Pixels.Num(), 128 * 128);
		TestEqual(*FString::Printf(TEXT("zoom %d diagnostic"), Level), Error, FString());
	}
	// ACMF: the fixture's building in landblock 0x0000 stands at (24, 48) m, unturned, its model a 12 x 8 m rectangle,
	// so it covers x 18..30 m and y 44..52 m: pixels 12..20 across and rows 94..98 down (128 to the 192 m landblock).
	{
		TArray<FColor> Pixels;
		Error.Reset();
		TestTrue(TEXT("the building's tile renders"), Pack->RenderTile({0, 0, 0}, Pixels, Error));
		const auto IsBuilding = [&Pixels](int32 X, int32 Y)
		{
			const FColor& Pixel = Pixels[Y * MattekarMapRuntimePrivate::TilePixels + X];
			return Pixel == MattekarMapRuntimePrivate::BuildingFill || Pixel == MattekarMapRuntimePrivate::BuildingOutline;
		};
		if (Pixels.Num() == 128 * 128)
		{
			TestTrue(TEXT("its middle is building"), IsBuilding(16, 96));
			TestTrue(TEXT("so is its east end, 5 m out (wider than v1's square)"), IsBuilding(19, 96));
			TestFalse(TEXT("ground past its east wall"), IsBuilding(22, 96));
			TestFalse(TEXT("ground past its north wall"), IsBuilding(16, 91));
		}
	}
	TArray<FColor> InvalidPixels;
	TestFalse(TEXT("out-of-world tile rejects"),
		Pack->RenderTile({8, 1, 0}, InvalidPixels, Error));

	TArray<uint8> Bytes;
	TestTrue(TEXT("fixture bytes load"), FFileHelper::LoadFileToArray(Bytes, *PackPath));
	if (Bytes.Num() > 96)
	{
		Bytes.SetNum(96);
		const FString TempDir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("MapP2Tests"));
		IFileManager::Get().MakeDirectory(*TempDir, true);
		const FString TruncatedPath = FPaths::Combine(TempDir, TEXT("truncated.acmap"));
		TestTrue(TEXT("truncated fixture writes"), FFileHelper::SaveArrayToFile(Bytes, *TruncatedPath));
		Error.Reset();
		bUnsupported = false;
		TestFalse(TEXT("truncated pack fails closed"),
			FMattekarMapPack::Load(TruncatedPath, IdentityPath, Error, bUnsupported).IsValid());
		TestFalse(TEXT("truncation is not unsupported-format"), bUnsupported);
		TestFalse(TEXT("truncation has bounded diagnostic"), Error.IsEmpty());
		IFileManager::Get().Delete(*TruncatedPath, false, true, true);
	}
	FString ProofResult;
	const bool bRuntimeProof = RunMattekarMapRuntimeProof(ProofResult);
	TestTrue(*FString::Printf(TEXT("native runtime proof: %s"), *ProofResult), bRuntimeProof);
	FString SurfaceResult;
	const bool bSurfaceProof = RunMattekarMapSurfaceProof(SurfaceResult);
	TestTrue(*FString::Printf(TEXT("native surface proof: %s"), *SurfaceResult), bSurfaceProof);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarMapCoarsePaletteTerrainTypeTest,
	"Mattekar.Map.CoarsePaletteTerrainType",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarMapCoarsePaletteTerrainTypeTest::RunTest(const FString&)
{
	// ACTW terrain words are raw CellLandblock.Terrain: bits 0-1 road, bits 2-6 type, bits
	// 11-15 scenery. Snow (type 15) and packed dirt (type 7) differ only above bit 4, so a
	// mask of the low bits would put them in one coarse-palette slot.
	constexpr uint16 SnowType = 15;
	constexpr uint16 PackedDirtType = 7;
	constexpr uint16 RoadBits = 0x3;
	constexpr uint16 SceneryBits = 0x5800;
	const uint16 Snow = static_cast<uint16>(SnowType << 2);
	const uint16 SnowOnRoad = static_cast<uint16>(Snow | RoadBits | SceneryBits);
	const uint16 PackedDirt = static_cast<uint16>(PackedDirtType << 2);
	const uint16 PackedDirtOnRoad = static_cast<uint16>(PackedDirt | 0x1);

	TestEqual(TEXT("snow's type"), MattekarMapRuntimePrivate::TerrainType(Snow), 15);
	TestEqual(TEXT("road and scenery bits do not change the type"),
		MattekarMapRuntimePrivate::TerrainType(SnowOnRoad), MattekarMapRuntimePrivate::TerrainType(Snow));
	TestEqual(TEXT("a road bit does not change packed dirt's type"),
		MattekarMapRuntimePrivate::TerrainType(PackedDirtOnRoad),
		MattekarMapRuntimePrivate::TerrainType(PackedDirt));
	TestNotEqual(TEXT("snow and packed dirt take different slots"),
		MattekarMapRuntimePrivate::TerrainType(SnowOnRoad),
		MattekarMapRuntimePrivate::TerrainType(PackedDirtOnRoad));

	const FColor White(240, 240, 240);
	const FColor Brown(120, 90, 60);
	MattekarMapRuntimePrivate::FCoarsePaletteAccumulator Accumulator;
	Accumulator.Add(Snow, White);
	Accumulator.Add(SnowOnRoad, White);
	Accumulator.Add(PackedDirt, Brown);
	Accumulator.Add(PackedDirtOnRoad, Brown);
	TStaticArray<FColor, 32> Palette;
	Accumulator.Resolve(Palette);
	TestEqual(TEXT("snow on and off a road draws as snow"),
		Palette[MattekarMapRuntimePrivate::TerrainType(SnowOnRoad)], White);
	TestEqual(TEXT("packed dirt on and off a road draws as packed dirt"),
		Palette[MattekarMapRuntimePrivate::TerrainType(PackedDirtOnRoad)], Brown);
	TestEqual(TEXT("an unsampled type keeps its fallback colour"), Palette[20],
		MattekarMapRuntimePrivate::TerrainColor(20));
	return true;
}

#endif
