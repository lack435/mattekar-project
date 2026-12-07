#if WITH_DEV_AUTOMATION_TESTS

#include "AcOlthoiWideRoomGeneratorRaster.h"
#include "Misc/AutomationTest.h"

// Expected values come from Pillow 12.3 under CPython 3.14 on the same inputs
// (out/olthoi-port/scratch/raster/gen_known.py); exact.
static FString RasterRow(const AcOlthoiWideRoomGenerator::FRasterMask& Mask, int32 Row)
{
	FString Result;
	for (int32 X = 0; X < Mask.Width; ++X) { Result.AppendChar(Mask.Pixels[Row * Mask.Width + X] ? TEXT('#') : TEXT('.')); }
	return Result;
}

static uint32 RasterChecksum(const AcOlthoiWideRoomGenerator::FRasterMask& Mask)
{
	uint32 Hash = 2166136261u;
	for (const uint8 Byte : Mask.Pixels) { Hash = (Hash ^ Byte) * 16777619u; }
	return Hash;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOlthoiGeneratorRasterTest, "AcBridge.Dungeons.OlthoiWideRoom.Generator.Raster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOlthoiGeneratorRasterTest::RunTest(const FString&)
{
	using namespace AcOlthoiWideRoomGenerator;
	// A wide triangle, one clipped at the left edge with a horizontal base, and a sliver.
	FRasterMask Mask = MakeRasterMask(24, 16);
	const FVector2D Triangles[3][3] = {
		{FVector2D(2.7, 1.2), FVector2D(19.5, 4.5), FVector2D(6.1, 13.9)},
		{FVector2D(-3.2, 10.0), FVector2D(4.0, 10.0), FVector2D(1.5, 15.8)},
		{FVector2D(20.0, 2.0), FVector2D(23.9, 2.9), FVector2D(21.0, 2.4)}};
	for (const FVector2D (&Triangle)[3] : Triangles) { FillPolygon(Mask, Triangle, 255); }
	const TCHAR* const Rows[16] = {
		TEXT("........................"), TEXT("..#....................."), TEXT("..#######...........####"),
		TEXT("...###########.........."), TEXT("...#################...."), TEXT("...################....."),
		TEXT("....#############......."), TEXT("....############........"), TEXT("....##########.........."),
		TEXT(".....########..........."), TEXT("###########............."), TEXT("####.#####.............."),
		TEXT("####..##................"), TEXT("###...#................."), TEXT("###....................."),
		TEXT(".#......................")};
	for (int32 Row = 0; Row < 16; ++Row) { TestEqual(FString::Printf(TEXT("fill row %d"), Row), RasterRow(Mask, Row), FString(Rows[Row])); }
	const FRasterMask Grown = MaxFilter(Mask, 13);
	uint8 Value = 0;
	TestTrue(TEXT("max (12, 12)"), Grown.TryGet(12, 12, Value) && Value == 255);
	TestTrue(TEXT("max (23, 15)"), Grown.TryGet(23, 15, Value) && Value == 0);
	const FRasterMask Blurred = GaussianBlur(Grown, 6.0f);
	const uint8 Expected[24] = {255, 255, 255, 255, 255, 255, 255, 254, 253, 252, 251, 250, 248, 245, 243, 239, 236, 233, 230, 226, 223,
		220, 218, 216};
	for (int32 X = 0; X < 24; ++X)
	{
		TestTrue(FString::Printf(TEXT("blur (%d, 8)"), X), Blurred.TryGet(X, 8, Value) && Value == Expected[X]);
	}
	TestTrue(TEXT("getpixel wraps negative indices"), Blurred.TryGet(-1, -1, Value) && Value == 168);
	TestFalse(TEXT("getpixel outside"), Blurred.TryGet(24, 0, Value));

	// The bank's mask size under 200 overlapping triangles in quarter-pixel steps, some off the image.
	FRasterMask Bank = MakeRasterMask(561, 181);
	uint32 State = 12345;
	const auto Next = [&State](uint32 Modulus)
	{
		State = static_cast<uint32>((static_cast<uint64>(State) * 1103515245ull + 12345ull) % 2147483648ull);
		return static_cast<double>(State % Modulus);
	};
	for (int32 Index = 0; Index < 200; ++Index)
	{
		// Draw the numbers in the script's order: one statement each.
		double Values[6] = {};
		Values[0] = Next((561 + 40) * 4) / 4. - 20.;
		Values[1] = Next((181 + 40) * 4) / 4. - 20.;
		for (int32 Slot = 2; Slot < 6; ++Slot) { Values[Slot] = Values[Slot % 2] + Next(321) / 4. - 40.; }
		const FVector2D Triangle[3] = {FVector2D(Values[0], Values[1]), FVector2D(Values[2], Values[3]), FVector2D(Values[4], Values[5])};
		FillPolygon(Bank, Triangle, 255);
	}
	const FRasterMask BankGrown = MaxFilter(Bank, 13);
	TestEqual(TEXT("bank fill checksum"), RasterChecksum(Bank), 0x1aff2290u);
	TestEqual(TEXT("bank max checksum"), RasterChecksum(BankGrown), 0x3531f0edu);
	TestEqual(TEXT("bank blur checksum"), RasterChecksum(GaussianBlur(BankGrown, 6.0f)), 0xe415945du);
	return true;
}

#endif
