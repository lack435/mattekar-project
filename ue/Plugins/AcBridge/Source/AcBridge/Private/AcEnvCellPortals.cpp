#include "AcEnvCellPortals.h"
#include "AcEnvCellPatch.h"

static constexpr int32 AcPortalsHeaderBytes = 16;
// A polygon record: its id and box, then from v6 its plane (normal and distance).
static constexpr int32 AcPortalsPolygonBytes = 2 + 24;
static constexpr int32 AcPortalsPlaneBytes = 16;
static constexpr int32 AcPortalsTableEntryBytes = 2 + 4 + 8;

static uint16 ReadPortalsU16(const uint8* Bytes)
{
	return static_cast<uint16>(Bytes[0] | (Bytes[1] << 8));
}

static uint32 ReadPortalsU32(const uint8* Bytes)
{
	return static_cast<uint32>(Bytes[0]) | (static_cast<uint32>(Bytes[1]) << 8) |
		(static_cast<uint32>(Bytes[2]) << 16) | (static_cast<uint32>(Bytes[3]) << 24);
}

static FVector ReadPortalsVector(const uint8* Bytes)
{
	float Value[3] = {};
	FMemory::Memcpy(Value, Bytes, sizeof(Value));
	return FVector(Value[0], Value[1], Value[2]);
}

// The regions the dressing can use: a convex counter-clockwise outline inside the tile, a floor at the cell's
// floor, a ceiling covering the whole square (the saved ceiling kit's footprint).
static bool IsUsableRegion(const FAcEnvCellRegion& Region)
{
	const int32 Points = Region.Outline.Num();
	if ((Region.Kind != 1 && Region.Kind != 2) || !FMath::IsFinite(Region.Height) || Points < 3 || Points > 32)
	{
		return false;
	}
	double Area = 0.0;
	for (int32 Point = 0; Point < Points; ++Point)
	{
		const FVector2D& A = Region.Outline[Point];
		const FVector2D& B = Region.Outline[(Point + 1) % Points];
		const FVector2D& C = Region.Outline[(Point + 2) % Points];
		Area += FVector2D::CrossProduct(A, B) * 0.5;
		if (A.ContainsNaN() || FMath::Abs(A.X) > 5.001 || FMath::Abs(A.Y) > 5.001 || FVector2D::CrossProduct(B - A, C - B) <= 0.000001)
		{
			return false;
		}
		if (Region.Kind == 2 && (!FMath::IsNearlyEqual(FMath::Abs(A.X), 5.0, .001) || !FMath::IsNearlyEqual(FMath::Abs(A.Y), 5.0, .001)))
		{
			return false;
		}
	}
	return Area >= .01 && !(Region.Kind == 1 && FMath::Abs(Region.Height) > .001f) &&
		!(Region.Kind == 2 && (Points != 4 || !FMath::IsNearlyEqual(Area, 100.0, .001)));
}

bool FAcEnvCellPortals::Parse(TArray<uint8>&& InBytes, FString& OutError)
{
	Bytes.Reset();
	Polygons.Reset();
	Arches.Reset();
	Regions.Reset();
	Tunnels.Reset();
	Patches.Reset();
	EarthOpenings.Reset();
	Blocks.Reset();
	const int64 Size = InBytes.Num();
	if (Size < AcPortalsHeaderBytes || FMemory::Memcmp(InBytes.GetData(), "ACEP", 4) != 0)
	{
		OutError = TEXT("not an ACEP blob");
		return false;
	}
	const uint8* Data = InBytes.GetData();
	const uint32 Version = ReadPortalsU32(Data + 4);
	if (Version < 1 || Version > 6)
	{
		OutError = FString::Printf(TEXT("unsupported ACEP version %u"), Version);
		return false;
	}
	const uint32 ShapeCount = ReadPortalsU32(Data + 8);
	const uint32 BlockCount = ReadPortalsU32(Data + 12);
	int64 Cursor = AcPortalsHeaderBytes;
	const int32 PolygonBytes = AcPortalsPolygonBytes + (Version >= 6 ? AcPortalsPlaneBytes : 0);
	TMap<uint64, FPolygon> ParsedPolygons;
	TMap<uint32, FAcEnvCellArch> ParsedArches;
	TMap<uint32, TArray<FAcEnvCellRegion>> ParsedRegions;
	TMap<uint32, FAcEnvCellTunnel> ParsedTunnels;
	TMap<uint32, TArray<FAcEnvCellPatch>> ParsedPatches;
	TMap<uint64, uint8> ParsedEarthOpenings;
	for (uint32 Shape = 0; Shape < ShapeCount; ++Shape)
	{
		if (Cursor + 6 > Size)
		{
			OutError = TEXT("ACEP shape table is truncated");
			return false;
		}
		const uint32 ShapeKey = ReadPortalsU32(Data + Cursor);
		const uint16 PolygonCount = ReadPortalsU16(Data + Cursor + 4);
		Cursor += 6;
		if (Cursor + static_cast<int64>(PolygonCount) * PolygonBytes > Size)
		{
			OutError = FString::Printf(TEXT("ACEP shape 0x%08X is truncated"), ShapeKey);
			return false;
		}
		for (uint16 Polygon = 0; Polygon < PolygonCount; ++Polygon)
		{
			const uint8* Record = Data + Cursor + Polygon * PolygonBytes;
			FPolygon& Parsed = ParsedPolygons.Add((static_cast<uint64>(ShapeKey) << 16) | ReadPortalsU16(Record));
			Parsed.Min = ReadPortalsVector(Record + 2);
			Parsed.Max = ReadPortalsVector(Record + 14);
			if (Version >= 6)
			{
				// A zero normal is the export's "not planar"; anything else not unit is ignored, keeping the box.
				const FVector Normal = ReadPortalsVector(Record + 26);
				float Distance = 0.0f;
				FMemory::Memcpy(&Distance, Record + 38, sizeof(Distance));
				if (!Normal.ContainsNaN() && FMath::IsFinite(Distance) && FMath::IsNearlyEqual(Normal.SizeSquared(), 1.0, .01))
				{
					Parsed.bHasPlane = true;
					Parsed.Normal = Normal.GetUnsafeNormal();
					Parsed.Distance = Distance;
				}
			}
		}
		Cursor += static_cast<int64>(PolygonCount) * PolygonBytes;
		if (Version >= 2)
		{
			if (Cursor + 1 > Size)
			{
				OutError = TEXT("ACEP arch flag is truncated");
				return false;
			}
			FAcEnvCellArch Arch;
			Arch.Profile = Data[Cursor++];
			if (Arch.Profile)
			{
				if (Arch.Profile > 2 || Cursor + 35 > Size)
				{
					OutError = TEXT("ACEP arch record is invalid or truncated");
					return false;
				}
				Arch.Center = ReadPortalsVector(Data + Cursor);
				float Normal[2] = {};
				FMemory::Memcpy(Normal, Data + Cursor + 12, sizeof(Normal));
				Arch.Normal = FVector2D(Normal[0], Normal[1]);
				float Dimensions[3] = {};
				FMemory::Memcpy(Dimensions, Data + Cursor + 20, sizeof(Dimensions));
				Arch.Width = Dimensions[0]; Arch.Height = Dimensions[1]; Arch.Depth = Dimensions[2];
				Arch.FloorSlot = ReadPortalsU16(Data + Cursor + 32);
				Cursor += 34;
				for (TArray<uint16>* Slots : {&Arch.StyleSlots, &Arch.MaskSlots})
				{
					if (Cursor + 1 > Size)
					{
						OutError = TEXT("ACEP arch slots are truncated");
						return false;
					}
					const uint8 Count = Data[Cursor++];
					if (Count == 0 || Cursor + static_cast<int64>(Count) * 2 > Size)
					{
						OutError = TEXT("ACEP arch slots are invalid or truncated");
						return false;
					}
					for (uint8 Slot = 0; Slot < Count; ++Slot)
					{
						Slots->Add(ReadPortalsU16(Data + Cursor));
						Cursor += 2;
					}
				}
				const float Width = Arch.Profile == 1 ? 8.0f : 3.2f;
				const float Depth = Arch.Profile == 1 ? 3.93334f : 2.78128f;
				if (Arch.Center.ContainsNaN() || Arch.Normal.ContainsNaN() ||
					!FMath::IsNearlyEqual(Arch.Normal.SizeSquared(), 1.0, 0.01) ||
					!FMath::IsNearlyEqual(Arch.Width, Width, 0.02f) ||
					!FMath::IsNearlyEqual(Arch.Height, 5.0f, 0.02f) ||
					!FMath::IsNearlyEqual(Arch.Depth, Depth, 0.02f) ||
					Arch.MaskSlots.Contains(Arch.FloorSlot) ||
					Arch.StyleSlots.ContainsByPredicate([&Arch](uint16 Slot) { return !Arch.MaskSlots.Contains(Slot); }))
				{
					OutError = TEXT("ACEP arch fit is invalid");
					return false;
				}
				ParsedArches.Add(ShapeKey, MoveTemp(Arch));
			}
		}
		TArray<FAcEnvCellRegion> StoredRegions;
		if (Version >= 3)
		{
			if (Cursor + 1 > Size) { OutError = TEXT("ACEP region count is truncated"); return false; }
			const uint8 Count = Data[Cursor++];
			for (uint8 Index = 0; Index < Count; ++Index)
			{
				if (Cursor + 8 > Size) { OutError = TEXT("ACEP region header is truncated"); return false; }
				FAcEnvCellRegion Region;
				Region.Kind = Data[Cursor];
				Region.Slot = ReadPortalsU16(Data + Cursor + 1);
				FMemory::Memcpy(&Region.Height, Data + Cursor + 3, 4);
				const uint8 Points = Data[Cursor + 7];
				Cursor += 8;
				if ((Region.Kind != 1 && Region.Kind != 2) || !FMath::IsFinite(Region.Height) ||
					Points < 3 || Points > 32 || Cursor + Points * 8 > Size)
				{
					OutError = TEXT("ACEP region is invalid or truncated"); return false;
				}
				for (uint8 Point = 0; Point < Points; ++Point)
				{
					float Coordinate[2] = {};
					FMemory::Memcpy(Coordinate, Data + Cursor, 8);
					Region.Outline.Emplace(Coordinate[0], Coordinate[1]);
					Cursor += 8;
				}
				// Unsupported geometry must not discard valid portals/arches.
				if (IsUsableRegion(Region)) { StoredRegions.Add(MoveTemp(Region)); }
			}
		}
		if (Version >= 4)
		{
			if (Cursor + 2 > Size) { OutError = TEXT("ACEP tunnel header is truncated"); return false; }
			FAcEnvCellTunnel Tunnel;
			Tunnel.Part = Data[Cursor++];
			const uint8 Masks = Data[Cursor++];
			if (Tunnel.Part > 4 || Masks > 16 || (Tunnel.Part == 0) != (Masks == 0) || Cursor + Masks * 2 + 1 > Size)
			{
				OutError = TEXT("ACEP tunnel profile is invalid or truncated"); return false;
			}
			for (uint8 Index = 0; Index < Masks; ++Index)
			{
				const uint16 Slot = ReadPortalsU16(Data + Cursor); Cursor += 2;
				if (Tunnel.MaskSlots.Contains(Slot)) { OutError = TEXT("ACEP tunnel repeats a slot"); return false; }
				Tunnel.MaskSlots.Add(Slot);
			}
			const uint8 Openings = Data[Cursor++];
			if (Cursor + Openings * 2 > Size) { OutError = TEXT("ACEP tunnel openings are truncated"); return false; }
			for (uint8 Index = 0; Index < Openings; ++Index)
			{
				const uint64 Key = (static_cast<uint64>(ShapeKey) << 16) | ReadPortalsU16(Data + Cursor); Cursor += 2;
				if (!ParsedPolygons.Contains(Key)) { OutError = TEXT("ACEP tunnel opening has no bounds"); return false; }
				ParsedEarthOpenings.Add(Key, Index);
			}
			if (Tunnel.Part) { ParsedTunnels.Add(ShapeKey, MoveTemp(Tunnel)); }
		}
		if (Version >= 5)
		{
			TArray<FAcEnvCellPatch>& ShapePatches = ParsedPatches.Add(ShapeKey);
			if (!AcEnvCellPatch::Read(Data, Size, Cursor, ShapePatches, OutError)) { return false; }
			// ADR 0055: the regions come from the patches at run time (an install before #4449 also wrote its own).
			StoredRegions = AcEnvCellPatch::Regions(ShapePatches);
			StoredRegions.RemoveAll([](const FAcEnvCellRegion& Region) { return !IsUsableRegion(Region); });
		}
		if (!StoredRegions.IsEmpty()) { ParsedRegions.Add(ShapeKey, MoveTemp(StoredRegions)); }
	}
	if (Cursor + static_cast<int64>(BlockCount) * AcPortalsTableEntryBytes > Size)
	{
		OutError = TEXT("ACEP block table is truncated");
		return false;
	}
	TMap<uint16, FBlockSpan> ParsedBlocks;
	ParsedBlocks.Reserve(static_cast<int32>(BlockCount));
	for (uint32 Block = 0; Block < BlockCount; ++Block)
	{
		const uint8* Entry = Data + Cursor + Block * AcPortalsTableEntryBytes;
		FBlockSpan Span;
		Span.CellCount = ReadPortalsU32(Entry + 2);
		FMemory::Memcpy(&Span.Offset, Entry + 6, sizeof(Span.Offset));
		// Each cell is at least its 3-byte header; FillBlock checks every record's own length.
		if (Span.Offset > static_cast<uint64>(Size) ||
			static_cast<uint64>(Span.CellCount) * 3 > static_cast<uint64>(Size) - Span.Offset)
		{
			OutError = FString::Printf(TEXT("ACEP block %u points past the blob"), Block);
			return false;
		}
		ParsedBlocks.Add(ReadPortalsU16(Entry), Span);
	}
	Bytes = MoveTemp(InBytes);
	Polygons = MoveTemp(ParsedPolygons);
	Arches = MoveTemp(ParsedArches);
	Regions = MoveTemp(ParsedRegions);
	Tunnels = MoveTemp(ParsedTunnels);
	Patches = MoveTemp(ParsedPatches);
	EarthOpenings = MoveTemp(ParsedEarthOpenings);
	Blocks = MoveTemp(ParsedBlocks);
	return true;
}

void FAcEnvCellPortals::FillBlock(uint32 LandblockWord, TMap<uint32, FAcEnvCell>& CellsByFullId) const
{
	const uint32 Word = LandblockWord & 0xFFFFu;
	const FBlockSpan* Span = Blocks.Find(static_cast<uint16>(Word));
	if (!Span)
	{
		return;
	}
	const uint8* Data = Bytes.GetData();
	const uint64 Size = static_cast<uint64>(Bytes.Num());
	uint64 Cursor = Span->Offset;
	for (uint32 Index = 0; Index < Span->CellCount; ++Index)
	{
		if (Cursor + 3 > Size)
		{
			return;
		}
		const uint16 CellIndex = ReadPortalsU16(Data + Cursor);
		const uint8 PortalCount = Data[Cursor + 2];
		Cursor += 3;
		if (Cursor + PortalCount * 4ull > Size)
		{
			return;
		}
		FAcEnvCell* Cell = CellsByFullId.Find((Word << 16) | CellIndex);
		if (Cell)
		{
			Cell->Portals.Reset(PortalCount);
			FillShape(*Cell);
		}
		for (uint8 Portal = 0; Portal < PortalCount; ++Portal)
		{
			const uint8* Record = Data + Cursor + Portal * 4;
			if (!Cell)
			{
				continue;
			}
			FAcEnvCellPortal& Out = Cell->Portals.AddDefaulted_GetRef();
			Out.OtherCell = ReadPortalsU16(Record + 2);
			Out.PolygonId = ReadPortalsU16(Record);
			FillPortal(Cell->ShapeKey, Out);
		}
		Cursor += PortalCount * 4ull;
	}
}

void FAcEnvCellPortals::FillShape(FAcEnvCell& Cell) const
{
	Cell.Arch = Arches.FindRef(Cell.ShapeKey);
	Cell.Regions = Regions.FindRef(Cell.ShapeKey);
	Cell.Tunnel = Tunnels.FindRef(Cell.ShapeKey);
	Cell.Patches = Patches.FindRef(Cell.ShapeKey);
}

void FAcEnvCellPortals::FillPortal(uint32 ShapeKey, FAcEnvCellPortal& Out) const
{
	const uint64 PolygonKey = (static_cast<uint64>(ShapeKey) << 16) | Out.PolygonId;
	if (const uint8* EarthOpening = EarthOpenings.Find(PolygonKey))
	{
		Out.bEarthOpening = true;
		Out.EarthOpeningIndex = *EarthOpening;
	}
	if (const FPolygon* Polygon = Polygons.Find(PolygonKey))
	{
		Out.bHasBounds = true;
		Out.Min = Polygon->Min;
		Out.Max = Polygon->Max;
		Out.bHasPlane = Polygon->bHasPlane;
		Out.PlaneNormal = Polygon->Normal;
		Out.PlaneDistance = Polygon->Distance;
	}
}

void FAcEnvCellPortals::FillStreamedCellShape(FAcEnvCell& Cell) const
{
	FillShape(Cell);
	for (FAcEnvCellPortal& Portal : Cell.Portals)
	{
		FillPortal(Cell.ShapeKey, Portal);
	}
}
