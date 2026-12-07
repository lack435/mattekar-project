#include "AcLandblockObjectCells.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLandblockObjectCellsTest,
	"Mattekar.WorldStream.LandblockObjectCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static void AppendObjectCellsLittle(TArray<uint8>& Bytes, uint32 Value, int32 Width)
{
	for (int32 Index = 0; Index < Width; ++Index)
	{
		Bytes.Add(static_cast<uint8>(Value >> (8 * Index)));
	}
}

// The layout datpipe's LandblockObjectCells.Encode writes (its geometry-self-test checks the same).
static TArray<uint8> ObjectCellsBlob(uint32 Version, uint32 DeclaredCount,
	const TArray<TTuple<uint16, uint16, uint32>>& Records)
{
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>("ACOC"), 4);
	AppendObjectCellsLittle(Bytes, Version, 4);
	AppendObjectCellsLittle(Bytes, DeclaredCount, 4);
	for (const TTuple<uint16, uint16, uint32>& Record : Records)
	{
		AppendObjectCellsLittle(Bytes, Record.Get<0>(), 2);
		AppendObjectCellsLittle(Bytes, Record.Get<1>(), 2);
		AppendObjectCellsLittle(Bytes, Record.Get<2>(), 4);
	}
	return Bytes;
}

bool FAcLandblockObjectCellsTest::RunTest(const FString&)
{
	// Holtburg's general store: its two corner lanterns hang in cells 0x013F and 0x0141.
	const TArray<TTuple<uint16, uint16, uint32>> Records = {
		MakeTuple(uint16(0xA9B4), uint16(0x013F), 0x40000011u),
		MakeTuple(uint16(0xA9B4), uint16(0x0141), 0x40000012u),
		MakeTuple(uint16(0x0012), uint16(0x0100), 0x40000011u),
	};
	FAcLandblockObjectCells Cells;
	FString Error;
	TestTrue(TEXT("a well-formed blob parses"), Cells.Parse(ObjectCellsBlob(1, 3, Records), Error));
	TestEqual(TEXT("every record is kept"), Cells.Num(), 3);
	TestEqual(TEXT("a lantern resolves to its full cell id"), Cells.FindCell(0xA9B4, 0x40000012u), 0xA9B40141u);
	TestEqual(TEXT("the same placement id in another block is its own record"),
		Cells.FindCell(0x0012, 0x40000011u), 0x00120100u);
	TestEqual(TEXT("an outdoor lamp has no cell"), Cells.FindCell(0xA9B4, 0x40000013u), 0u);
	TestEqual(TEXT("a placement without identity has no cell"), Cells.FindCell(0xA9B4, 0u), 0u);

	TestFalse(TEXT("a newer version is refused"), Cells.Parse(ObjectCellsBlob(2, 3, Records), Error));
	TestEqual(TEXT("a refused blob leaves nothing interior"), Cells.Num(), 0);
	TestFalse(TEXT("a count that disagrees with the records is refused"),
		Cells.Parse(ObjectCellsBlob(1, 4, Records), Error));
	TArray<uint8> Truncated = ObjectCellsBlob(1, 3, Records);
	Truncated.SetNum(Truncated.Num() - 1);
	TestFalse(TEXT("a truncated blob is refused"), Cells.Parse(Truncated, Error));
	TestFalse(TEXT("a record outside the EnvCell range is refused"),
		Cells.Parse(ObjectCellsBlob(1, 1, {MakeTuple(uint16(0xA9B4), uint16(0x0021), 0x40000011u)}), Error));
	TArray<uint8> WrongMagic = ObjectCellsBlob(1, 3, Records);
	WrongMagic[0] = 'X';
	TestFalse(TEXT("another blob is refused"), Cells.Parse(WrongMagic, Error));
	return true;
}
#endif
