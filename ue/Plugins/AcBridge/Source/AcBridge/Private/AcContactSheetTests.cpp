#include "Util/AcContactSheet.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ImageCore.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcContactSheetTileTest, "AcBridge.Capture.ContactSheet",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcContactSheetTileTest::RunTest(const FString& Parameters)
{
	// Five 32-pixel frames, each one flat colour, three to a row: two rows, the last one short.
	constexpr int32 Size = 32;
	TArray<FImage> Frames;
	for (int32 Index = 0; Index < 5; ++Index)
	{
		FImage& Frame = Frames.AddDefaulted_GetRef();
		Frame.Init(Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		for (FColor& Pixel : Frame.AsBGRA8())
		{
			Pixel = FColor(40 * Index, 100, 200, 255);
		}
	}
	FImage Sheet;
	AcContactSheet::Tile(Frames, 3, true, Sheet);
	TestEqual(TEXT("three columns wide"), static_cast<int32>(Sheet.SizeX), 3 * Size);
	TestEqual(TEXT("two rows tall"), static_cast<int32>(Sheet.SizeY), 2 * Size);
	const TArrayView64<const FColor> Pixels = Sheet.AsBGRA8();
	auto At = [&Pixels](int32 X, int32 Y) { return Pixels[static_cast<int64>(Y) * 3 * Size + X]; };
	// Away from the seam and the number in each top left corner, a cell shows its own frame.
	TestEqual(TEXT("frame 2 lands in row 1, column 3"), At(2 * Size + 20, 20), FColor(80, 100, 200, 255));
	TestEqual(TEXT("frame 4 lands in row 2, column 2"), At(Size + 20, Size + 20), FColor(160, 100, 200, 255));
	TestEqual(TEXT("a one-pixel seam frames each cell"), At(Size, 20), FColor(8, 8, 10, 255));
	TestEqual(TEXT("the missing sixth cell stays background"), At(2 * Size + 20, Size + 20), FColor(8, 8, 10, 255));
	// Numbered per row: row 2's first cell carries a 1, drawn white, like row 1's.
	bool bRowOneNumbered = false;
	bool bRowTwoNumbered = false;
	for (int32 Y = 0; Y < 16; ++Y)
	{
		for (int32 X = 0; X < 16; ++X)
		{
			bRowOneNumbered |= At(X, Y) == FColor::White;
			bRowTwoNumbered |= At(X, Size + Y) == FColor::White;
		}
	}
	TestTrue(TEXT("row 1 is numbered"), bRowOneNumbered);
	TestTrue(TEXT("row 2 starts its numbers again"), bRowTwoNumbered);
	FImage Empty;
	AcContactSheet::Tile(TArray<FImage>(), 3, true, Empty);
	TestEqual(TEXT("no frames, no sheet"), static_cast<int32>(Empty.SizeX), 0);
	return true;
}

#endif
