#include "AcTerrainHighlights.h"

#include "AcWorldStreamer.h"
#include "MattekarPlayerSettings.h"
#include "Misc/AutomationTest.h"
#include "Util/AcFrameMath.h"
#include "Util/AcTerrainMath.h"

/** The normal opacities (#8413), which Highlight Opacity scales together. */
static constexpr uint8 SlopeAlpha = 150;
static constexpr uint8 WaterAlpha = 120;

FColor AcTerrainHighlights::GetTint(EAcTerrainHighlightColor Color, uint8 NormalAlpha, float OpacityPercent)
{
	const uint8 Alpha = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(NormalAlpha * OpacityPercent / 100.0f), 0, 255));
	switch (Color)
	{
	case EAcTerrainHighlightColor::Orange:
		return FColor(255, 130, 0, Alpha);
	case EAcTerrainHighlightColor::Yellow:
		return FColor(255, 225, 0, Alpha);
	case EAcTerrainHighlightColor::SkyBlue:
		return FColor(60, 190, 255, Alpha);
	case EAcTerrainHighlightColor::Blue:
		return FColor(0, 70, 255, Alpha);
	case EAcTerrainHighlightColor::Magenta:
		return FColor(255, 0, 255, Alpha);
	default:
		return FColor(255, 24, 24, Alpha);
	}
}

FColor AcTerrainHighlights::GetSlopeTint(const UMattekarPlayerSettings& Settings)
{
	return GetTint(Settings.GetSlopeHighlightColor(), SlopeAlpha, Settings.GetTerrainHighlightOpacity());
}

FColor AcTerrainHighlights::GetWaterTint(const UMattekarPlayerSettings& Settings)
{
	return GetTint(Settings.GetWaterHighlightColor(), WaterAlpha, Settings.GetTerrainHighlightOpacity());
}

bool AcTerrainHighlights::BuildBlock(const UAcWorldStreamer& Streamer, uint32 Block, const FBuildOptions& Options,
	FBlockTriangles& Out)
{
	using namespace AcTerrainMath;
	constexpr int32 Vertices = AcBlockVertexSide * AcBlockVertexSide;
	constexpr float CellCentimeters = AcUtil::AcLandblockMeters / AcBlockCellSide * AcUtil::AcToUe;
	float Heights[Vertices]{};
	unsigned char Types[Vertices]{};
	for (int32 X = 0; X < AcBlockVertexSide; ++X)
	{
		for (int32 Y = 0; Y < AcBlockVertexSide; ++Y)
		{
			uint8 Type = 0;
			if (!Streamer.GetTerrainVertex(Block, X, Y, Heights[X * AcBlockVertexSide + Y], Type))
			{
				return false;
			}
			Types[X * AcBlockVertexSide + Y] = Type;
		}
	}
	const int32 BlockX = static_cast<int32>((Block >> 8) & 0xFFu);
	const int32 BlockY = static_cast<int32>(Block & 0xFFu);
	bool Steep[AcBlockTriangles]{};
	const bool bWholeWater = AcClassifyBlockHighlights(BlockX, BlockY, Heights, Types, CellCentimeters, Steep);
	for (int32 X = 0; X < AcBlockCellSide; ++X)
	{
		for (int32 Y = 0; Y < AcBlockCellSide; ++Y)
		{
			const int32 LL = AcVertexIndex(X, Y, AcBlockVertexSide);
			const int32 LR = AcVertexIndex(X + 1, Y, AcBlockVertexSide);
			int32 Cell[6]{};
			AcCellTriangles(AcSplitDir(BlockX, BlockY, X, Y), LL, LR, LL + 1, LR + 1, Cell);
			for (int32 Triangle = 0; Triangle < 2; ++Triangle)
			{
				// An impassable block is tinted whole; its steep faces (rare under the sea) need no second tint.
				const bool bWaterTriangle = Options.bWater && bWholeWater;
				TArray<FVector3f>* Target = bWaterTriangle ? &Out.Water
					: Options.bSlopes && Steep[(X * AcBlockCellSide + Y) * 2 + Triangle] ? &Out.Slope : nullptr;
				if (!Target)
				{
					continue;
				}
				const float Lift = bWaterTriangle ? Options.WaterLiftCentimeters : Options.SlopeLiftCentimeters;
				for (int32 Corner = 0; Corner < 3; ++Corner)
				{
					const int32 Index = Cell[Triangle * 3 + Corner];
					Target->Emplace(static_cast<float>(Index / AcBlockVertexSide) * CellCentimeters,
						-static_cast<float>(Index % AcBlockVertexSide) * CellCentimeters, Heights[Index] + Lift);
				}
			}
		}
	}
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcTerrainHighlightTintTest, "Mattekar.TerrainHighlights.Tint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcTerrainHighlightTintTest::RunTest(const FString&)
{
	UMattekarPlayerSettings* const Settings = NewObject<UMattekarPlayerSettings>();
	Settings->ResetPlayerFacingDefaults();
	TestEqual(TEXT("slopes keep the red they had before the colours could change"),
		AcTerrainHighlights::GetSlopeTint(*Settings), FColor(255, 24, 24, 150));
	TestEqual(TEXT("and water its magenta"), AcTerrainHighlights::GetWaterTint(*Settings), FColor(255, 0, 255, 120));
	Settings->SetSlopeHighlightColor(EAcTerrainHighlightColor::Yellow);
	Settings->SetTerrainHighlightOpacity(1000.0f);
	const FColor Slope = AcTerrainHighlights::GetSlopeTint(*Settings);
	TestTrue(TEXT("a colour changes only its own highlight"), Slope.B == 0 && Slope.G > 200 &&
		AcTerrainHighlights::GetWaterTint(*Settings).B == 255);
	TestTrue(TEXT("the strongest still lets the ground through"), Slope.A > 150 && Slope.A < 255);
	Settings->SetTerrainHighlightOpacity(0.0f);
	TestTrue(TEXT("the weakest still shows"), AcTerrainHighlights::GetWaterTint(*Settings).A >= 40);
	return true;
}
#endif
