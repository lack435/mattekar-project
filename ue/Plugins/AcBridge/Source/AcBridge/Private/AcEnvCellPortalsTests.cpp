#include "AcEnvCellPortals.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcEnvCellPortalsTest,
	"Mattekar.WorldStream.EnvCellPortals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

static void AppendPortalsLittle(TArray<uint8>& Bytes, uint64 Value, int32 Width)
{
	for (int32 Index = 0; Index < Width; ++Index)
	{
		Bytes.Add(static_cast<uint8>(Value >> (8 * Index)));
	}
}

static void AppendPortalsVector(TArray<uint8>& Bytes, const FVector& Value)
{
	for (const float Component : {float(Value.X), float(Value.Y), float(Value.Z)})
	{
		Bytes.Append(reinterpret_cast<const uint8*>(&Component), sizeof(Component));
	}
}

// The layout datpipe's EnvCellPortals.Encode writes: the academy greeter room (8C04 cell 0x01AD,
// shape 0x01C90000) with its arch to the corridor and its ceiling up to a cap.
static TArray<uint8> PortalsBlob(uint32 Version, bool bArch = false)
{
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>("ACEP"), 4);
	AppendPortalsLittle(Bytes, Version, 4);
	AppendPortalsLittle(Bytes, 1, 4); // shapes
	AppendPortalsLittle(Bytes, 1, 4); // blocks
	AppendPortalsLittle(Bytes, 0x01C90000u, 4);
	AppendPortalsLittle(Bytes, 2, 2);
	AppendPortalsLittle(Bytes, 7, 2);
	AppendPortalsVector(Bytes, FVector(-5.0, -2.67, 0.0));
	AppendPortalsVector(Bytes, FVector(-5.0, 2.67, 3.75));
	const float Distances[] = {-5.0f, 0.0f};
	if (Version >= 6)
	{
		// The arch's plane, x = -5.
		AppendPortalsVector(Bytes, FVector(1.0, 0.0, 0.0));
		Bytes.Append(reinterpret_cast<const uint8*>(&Distances[0]), 4);
	}
	AppendPortalsLittle(Bytes, 9, 2);
	AppendPortalsVector(Bytes, FVector(-5.0, -5.0, 6.0));
	AppendPortalsVector(Bytes, FVector(5.0, 5.0, 6.0));
	if (Version >= 6)
	{
		// The ceiling's polygon is not planar: the export writes a zero normal.
		AppendPortalsVector(Bytes, FVector::ZeroVector);
		Bytes.Append(reinterpret_cast<const uint8*>(&Distances[1]), 4);
	}
	if (Version >= 2)
	{
		Bytes.Add(bArch ? 1 : 0);
		if (bArch)
		{
			AppendPortalsVector(Bytes, FVector(1.0, 2.0, 0.0));
			const float Values[] = {1.0f, 0.0f, 8.0f, 5.0f, 3.93334f};
			Bytes.Append(reinterpret_cast<const uint8*>(Values), sizeof(Values));
			AppendPortalsLittle(Bytes, 2, 2); // floor
			Bytes.Add(1); AppendPortalsLittle(Bytes, 1, 2); // styled shoulder
			Bytes.Add(2); AppendPortalsLittle(Bytes, 1, 2); AppendPortalsLittle(Bytes, 4, 2); // skin
		}
	}
	if (Version >= 3)
	{
		Bytes.Add(1); // one complete square ceiling region
		Bytes.Add(2);
		AppendPortalsLittle(Bytes, 3, 2);
		const float Height = 4.0f;
		Bytes.Append(reinterpret_cast<const uint8*>(&Height), 4);
		Bytes.Add(4);
		for (const FVector2D& Point : {FVector2D(-5,-5), FVector2D(5,-5), FVector2D(5,5), FVector2D(-5,5)})
		{
			const float Coordinates[] = {float(Point.X), float(Point.Y)};
			Bytes.Append(reinterpret_cast<const uint8*>(Coordinates), 8);
		}
	}
	if (Version >= 4)
	{
		Bytes.Add(3); Bytes.Add(4);
		for (uint16 Slot : {uint16(0), uint16(1), uint16(2), uint16(3)}) { AppendPortalsLittle(Bytes, Slot, 2); }
		Bytes.Add(1); AppendPortalsLittle(Bytes, 7, 2);
	}
	if (Version >= 5)
	{
		AppendPortalsLittle(Bytes, 1, 2);
		AppendPortalsLittle(Bytes, 14, 2);
		AppendPortalsVector(Bytes, FVector::UpVector);
		const float Height = -20.8f;
		Bytes.Append(reinterpret_cast<const uint8*>(&Height), 4);
		Bytes.Add(4);
		for (const FVector2D& Point : {FVector2D(-4,-19),FVector2D(10,-19),FVector2D(10,1),FVector2D(-4,1)})
		{
			const float Coordinates[] = {float(Point.X),float(Point.Y)};
			Bytes.Append(reinterpret_cast<const uint8*>(Coordinates),8);
		}
	}
	const uint64 Offset = Bytes.Num() + 14;
	AppendPortalsLittle(Bytes, 0x8C04, 2);
	AppendPortalsLittle(Bytes, 2, 4);
	AppendPortalsLittle(Bytes, Offset, 8);
	AppendPortalsLittle(Bytes, 0x01AD, 2);
	Bytes.Add(3);
	AppendPortalsLittle(Bytes, 7, 2);
	AppendPortalsLittle(Bytes, 0x01B4, 2);
	AppendPortalsLittle(Bytes, 9, 2);
	AppendPortalsLittle(Bytes, 0x02E2, 2);
	AppendPortalsLittle(Bytes, 11, 2); // a polygon the shape table lacks
	AppendPortalsLittle(Bytes, 0x01B5, 2);
	AppendPortalsLittle(Bytes, 0x02E2, 2);
	Bytes.Add(0);
	return Bytes;
}

// One v4 shape with earth openings 7 and 9 around ordinary polygon 8, and two copies listing them differently.
static TArray<uint8> TwoEarthOpeningsBlob()
{
	TArray<uint8> Bytes;
	Bytes.Append(reinterpret_cast<const uint8*>("ACEP"), 4);
	AppendPortalsLittle(Bytes, 4, 4);
	AppendPortalsLittle(Bytes, 1, 4); // shapes
	AppendPortalsLittle(Bytes, 1, 4); // blocks
	AppendPortalsLittle(Bytes, 0x01C90000u, 4);
	AppendPortalsLittle(Bytes, 3, 2);
	for (uint16 Polygon : {uint16(7), uint16(8), uint16(9)})
	{
		AppendPortalsLittle(Bytes, Polygon, 2);
		AppendPortalsVector(Bytes, FVector(Polygon, -1.0, 0.0));
		AppendPortalsVector(Bytes, FVector(Polygon, 1.0, 3.0));
	}
	Bytes.Add(0); // no arch
	Bytes.Add(0); // no regions
	Bytes.Add(0); Bytes.Add(0); // no tunnel profile or masks
	Bytes.Add(2); AppendPortalsLittle(Bytes, 7, 2); AppendPortalsLittle(Bytes, 9, 2);
	const uint64 Offset = Bytes.Num() + 14;
	AppendPortalsLittle(Bytes, 0x8C04, 2);
	AppendPortalsLittle(Bytes, 2, 4);
	AppendPortalsLittle(Bytes, Offset, 8);
	AppendPortalsLittle(Bytes, 0x0100, 2);
	Bytes.Add(3);
	for (uint16 Polygon : {uint16(7), uint16(8), uint16(9)})
	{
		AppendPortalsLittle(Bytes, Polygon, 2); AppendPortalsLittle(Bytes, 0x0200, 2);
	}
	AppendPortalsLittle(Bytes, 0x0101, 2);
	Bytes.Add(4);
	for (uint16 Polygon : {uint16(9), uint16(9), uint16(8), uint16(7)})
	{
		AppendPortalsLittle(Bytes, Polygon, 2); AppendPortalsLittle(Bytes, 0x0200, 2);
	}
	return Bytes;
}

bool FAcEnvCellPortalsTest::RunTest(const FString&)
{
	FAcEnvCellPortals Portals;
	FString Error;
	TestTrue(TEXT("a well-formed blob parses"), Portals.Parse(PortalsBlob(1), Error));
	TMap<uint32, FAcEnvCell> Cells;
	Cells.Add(0x8C0401AD).ShapeKey = 0x01C90000;
	Cells.Add(0x8C0402E2).ShapeKey = 0x00CA0000;
	Cells.Add(0x7C0401AD).ShapeKey = 0x01C90000;
	Portals.FillBlock(0x8C04, Cells);
	const TArray<FAcEnvCellPortal>& Greeter = Cells[0x8C0401AD].Portals;
	if (TestEqual(TEXT("every listed portal is kept"), Greeter.Num(), 3))
	{
		TestEqual(TEXT("the arch links to the corridor"), Greeter[0].OtherCell, uint16(0x01B4));
		TestTrue(TEXT("the arch carries its shape's polygon box"), Greeter[0].bHasBounds &&
			Greeter[0].Min.Equals(FVector(-5.0, -2.67, 0.0), 1e-3) && Greeter[0].Max.Equals(FVector(-5.0, 2.67, 3.75), 1e-3));
		TestTrue(TEXT("the ceiling links up to the cap"), Greeter[1].OtherCell == 0x02E2 && Greeter[1].bHasBounds);
		TestFalse(TEXT("a polygon the export could not read has no box"), Greeter[2].bHasBounds);
		TestTrue(TEXT("each portal keeps its opening polygon id"), Greeter[0].PolygonId == 7 && Greeter[1].PolygonId == 9 &&
			Greeter[2].PolygonId == 11);
	}
	TestTrue(TEXT("a cell without portals keeps none"), Cells[0x8C0402E2].Portals.IsEmpty());
	TestTrue(TEXT("another landblock's copy is not touched"), Cells[0x7C0401AD].Portals.IsEmpty());

	TestTrue(TEXT("v2 without an arch preserves portal reading"), Portals.Parse(PortalsBlob(2), Error));
	TestTrue(TEXT("v2 complete opening parses"), Portals.Parse(PortalsBlob(2, true), Error));
	Portals.FillBlock(0x8C04, Cells);
	const FAcEnvCellArch& Arch = Cells[0x8C0401AD].Arch;
	TestEqual(TEXT("opening profile decoded"), Arch.Profile, uint8(1));
	TestTrue(TEXT("opening local frame and slot roles decoded"), Arch.Center.Equals(FVector(1, 2, 0)) &&
		Arch.Normal.Equals(FVector2D(1, 0)) && Arch.FloorSlot == 2 && Arch.StyleSlots == TArray<uint16>({1}) &&
		Arch.MaskSlots == TArray<uint16>({1, 4}));
	TArray<uint8> BrokenArch = PortalsBlob(2, true);
	BrokenArch[74] = 3;
	TestFalse(TEXT("unknown arch profile is refused"), Portals.Parse(MoveTemp(BrokenArch), Error));
	BrokenArch = PortalsBlob(2, true);
	BrokenArch.SetNum(90);
	TestFalse(TEXT("truncated arch frame is refused"), Portals.Parse(MoveTemp(BrokenArch), Error));
	BrokenArch = PortalsBlob(2, true);
	BrokenArch[113] = 2; // first masked slot aliases the native floor
	TestFalse(TEXT("an unsafe floor mask is refused"), Portals.Parse(MoveTemp(BrokenArch), Error));
	TestTrue(TEXT("older installed metadata remains readable"), Portals.Parse(PortalsBlob(1), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestEqual(TEXT("v1 has no stale arch route"), Cells[0x8C0401AD].Arch.Profile, uint8(0));
	TestTrue(TEXT("v3 regions preserve portals and arches"), Portals.Parse(PortalsBlob(3, true), Error));
	Portals.FillBlock(0x8C04, Cells);
	const TArray<FAcEnvCellRegion>& Regions = Cells[0x8C0401AD].Regions;
	TestTrue(TEXT("region height, finish role and outline decoded"), Regions.Num() == 1 && Regions[0].Kind == 2 &&
		Regions[0].Slot == 3 && Regions[0].Height == 4 && Regions[0].Outline.Num() == 4);
	TArray<uint8> BrokenRegion = PortalsBlob(3);
	BrokenRegion.SetNum(90);
	TestFalse(TEXT("truncated region is refused"), Portals.Parse(MoveTemp(BrokenRegion), Error));
	BrokenRegion = PortalsBlob(3);
	const float BadCorner = 5.0f; // first corner aliases its neighbour; record length stays valid
	FMemory::Memcpy(BrokenRegion.GetData() + 84, &BadCorner, 4);
	TestTrue(TEXT("unusable region geometry preserves the rest of the blob"), Portals.Parse(MoveTemp(BrokenRegion), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestTrue(TEXT("only the invalid region is skipped"), Cells[0x8C0401AD].Regions.IsEmpty() && Cells[0x8C0401AD].Portals.Num() == 3);
	TestTrue(TEXT("legacy metadata parses after a region blob"), Portals.Parse(PortalsBlob(1), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestTrue(TEXT("legacy metadata removes stale region routes"), Cells[0x8C0401AD].Regions.IsEmpty());
	TestTrue(TEXT("v4 tunnel descriptors parse"), Portals.Parse(PortalsBlob(4), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestTrue(TEXT("profile, slot indices and portal geometry marker decoded"),
		Cells[0x8C0401AD].Tunnel.Part == 3 && Cells[0x8C0401AD].Tunnel.MaskSlots == TArray<uint16>({0,1,2,3}) &&
		Cells[0x8C0401AD].Portals[0].bEarthOpening && !Cells[0x8C0401AD].Portals[1].bEarthOpening);
	TestTrue(TEXT("legacy metadata parses after tunnel descriptors"), Portals.Parse(PortalsBlob(3), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestTrue(TEXT("legacy metadata clears tunnel state"), Cells[0x8C0401AD].Tunnel.Part == 0 &&
		!Cells[0x8C0401AD].Portals[0].bEarthOpening);
	TArray<uint8> BrokenTunnel = PortalsBlob(4);
	BrokenTunnel.SetNum(120);
	TestFalse(TEXT("truncated tunnel descriptor refused"), Portals.Parse(MoveTemp(BrokenTunnel), Error));
	TestTrue(TEXT("v5 patches preserve all older features"), Portals.Parse(PortalsBlob(5), Error));
	Portals.FillBlock(0x8C04,Cells);
	TestTrue(TEXT("large nonzero-height planar patch decoded"),Cells[0x8C0401AD].Patches.Num()==1 &&
		Cells[0x8C0401AD].Patches[0].Slot==14 && FMath::IsNearlyEqual(Cells[0x8C0401AD].Patches[0].Distance,-20.8f) &&
		Cells[0x8C0401AD].Patches[0].Outline[0].Equals(FVector2D(-4,-19)));
	TestTrue(TEXT("v4 remains readable after v5"),Portals.Parse(PortalsBlob(4),Error));
	Portals.FillBlock(0x8C04,Cells);
	TestTrue(TEXT("old metadata clears stale patch geometry"),Cells[0x8C0401AD].Patches.IsEmpty());
	TArray<uint8> BrokenPatch = PortalsBlob(5);
	BrokenPatch.SetNum(130);
	TestFalse(TEXT("truncated patch refused"),Portals.Parse(MoveTemp(BrokenPatch),Error));
	TestTrue(TEXT("two earth openings parse"), Portals.Parse(TwoEarthOpeningsBlob(), Error));
	TMap<uint32, FAcEnvCell> Copies;
	Copies.Add(0x8C040100).ShapeKey = 0x01C90000;
	Copies.Add(0x8C040101).ShapeKey = 0x01C90000;
	Portals.FillBlock(0x8C04, Copies);
	const TArray<FAcEnvCellPortal>& Listed = Copies[0x8C040100].Portals;
	const TArray<FAcEnvCellPortal>& Shifted = Copies[0x8C040101].Portals;
	if (TestEqual(TEXT("listed copy keeps its entries"), Listed.Num(), 3) && TestEqual(TEXT("shifted copy keeps its entries"), Shifted.Num(), 4))
	{
		TestTrue(TEXT("openings are named by their shape's record"), Listed[0].bEarthOpening && Listed[0].EarthOpeningIndex == 0 &&
			!Listed[1].bEarthOpening && Listed[2].bEarthOpening && Listed[2].EarthOpeningIndex == 1);
		TestTrue(TEXT("a repeated, reordered list keeps each opening's name"), Shifted[0].EarthOpeningIndex == 1 && Shifted[1].EarthOpeningIndex == 1 &&
			!Shifted[2].bEarthOpening && Shifted[3].bEarthOpening && Shifted[3].EarthOpeningIndex == 0);
	}
	TestTrue(TEXT("v6 portal planes preserve all older features"), Portals.Parse(PortalsBlob(6), Error));
	Portals.FillBlock(0x8C04, Cells);
	const TArray<FAcEnvCellPortal>& Planes = Cells[0x8C0401AD].Portals;
	if (TestEqual(TEXT("v6 keeps every listed portal"), Planes.Num(), 3))
	{
		TestTrue(TEXT("the arch carries its box and its plane"), Planes[0].Min.Equals(FVector(-5.0, -2.67, 0.0), 1e-3) &&
			Planes[0].bHasPlane && Planes[0].PlaneNormal.Equals(FVector(1, 0, 0), 1e-6) && FMath::IsNearlyEqual(Planes[0].PlaneDistance, -5.0));
		TestTrue(TEXT("a zero normal is no plane, the box stays"), Planes[1].bHasBounds && !Planes[1].bHasPlane);
		TestTrue(TEXT("the shape's later records still decode"), Cells[0x8C0401AD].Tunnel.Part == 3 && Cells[0x8C0401AD].Patches.Num() == 1);
	}
	TestTrue(TEXT("v5 remains readable after v6"), Portals.Parse(PortalsBlob(5), Error));
	Portals.FillBlock(0x8C04, Cells);
	TestFalse(TEXT("v5 clears stale portal planes"), Cells[0x8C0401AD].Portals[0].bHasPlane);
	TArray<uint8> ShortPlane = PortalsBlob(6);
	ShortPlane.SetNum(16 + 6 + 42 + 20);
	TestFalse(TEXT("a truncated portal plane is refused"), Portals.Parse(MoveTemp(ShortPlane), Error));
	TestFalse(TEXT("a newer version is refused"), Portals.Parse(PortalsBlob(7), Error));
	TestFalse(TEXT("a refused blob leaves nothing loaded"), Portals.IsLoaded());
	TArray<uint8> Truncated = PortalsBlob(1);
	Truncated.SetNum(40);
	TestFalse(TEXT("a truncated shape table is refused"), Portals.Parse(MoveTemp(Truncated), Error));
	TArray<uint8> WrongMagic = PortalsBlob(1);
	WrongMagic[0] = 'X';
	TestFalse(TEXT("another blob is refused"), Portals.Parse(MoveTemp(WrongMagic), Error));
	return true;
}
#endif
