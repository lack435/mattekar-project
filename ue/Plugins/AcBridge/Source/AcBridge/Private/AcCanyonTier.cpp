#include "AcCanyonTier.h"
#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Compression.h"
#include "Serialization/MemoryReader.h"

// tools/biome/canyon_tile.py uses little-endian packed rows, including the 14-byte index entry.
static constexpr int32 CanyonFieldTexels = FAcCanyonTile::Resolution * FAcCanyonTile::Resolution;
static constexpr int32 CanyonFieldBytes = CanyonFieldTexels * 9;
static constexpr uint32 MaxCanyonBlockBytes = 4 * 1024 * 1024;

bool FAcCanyonTier::Open(const FString& Filename)
{
	Entries.Reset();
	Path.Reset();
	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Filename));
	if (!Reader || Reader->TotalSize() < 40)
	{
		return false;
	}
	uint32 Magic = 0;
	uint16 Version = 0;
	uint16 Count = 0;
	*Reader << Magic << Version << Count;
	if (Magic != 0x4E434341u || Version != 1 || Count == 0)
	{
		return false;
	}
	Reader->Seek(40); // The nightly compares the remaining 32 bytes with the recipe and world inputs.
	int64 Offset = 40 + 14 * Count;
	TMap<uint32, FEntry> Directory;
	Directory.Reserve(Count);
	int32 PreviousWord = -1;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		uint16 Word = 0;
		FEntry Entry;
		*Reader << Word << Entry.Offset << Entry.Stored << Entry.Raw;
		if (Reader->IsError() || Word <= PreviousWord || Entry.Offset != Offset || !Entry.Stored
			|| Entry.Stored > MaxCanyonBlockBytes || Entry.Raw < CanyonFieldBytes
			|| Entry.Raw > MaxCanyonBlockBytes)
		{
			return false;
		}
		Offset += Entry.Stored;
		PreviousWord = Word;
		Directory.Add(Word, Entry);
	}
	if (Offset != Reader->TotalSize())
	{
		return false;
	}
	Path = Filename;
	Entries = MoveTemp(Directory);
	return true;
}

static bool ReadCanyonPlacements(FMemoryReader& Reader, EAcCanyonKind Kind, FAcCanyonTile& Tile)
{
	uint32 Count = 0;
	Reader << Count;
	const bool bGravel = Kind == EAcCanyonKind::Gravel;
	const bool bGrass = Kind == EAcCanyonKind::Grass;
	const bool bChips = Kind == EAcCanyonKind::Chips;
	const int32 Stride = bGravel ? 25 : (bGrass ? 16 : 17);
	if (Reader.IsError() || int64(Count) * Stride > Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		FAcCanyonPlacement& Placement = Tile.Placements.AddDefaulted_GetRef();
		Placement.Kind = Kind;
		Reader << Placement.PositionMeters.X << Placement.PositionMeters.Y;
		float Scale = 0.0f;
		if (bGravel)
		{
			float Aspect = 0.0f;
			float Rise = 0.0f;
			Reader << Scale << Aspect << Rise << Placement.YawDegrees;
			Placement.Scale = FVector3f(Scale / 30.0f, Scale * Aspect / 30.0f, Rise / 10.0f);
		}
		else if (bChips)
		{
			float AngleRadians = 0.0f;
			Reader << AngleRadians << Scale;
			Placement.YawDegrees = FMath::RadiansToDegrees(AngleRadians);
			Placement.Scale = FVector3f(Scale, Scale, 1.0f);
		}
		else
		{
			Reader << Scale << Placement.YawDegrees;
			Placement.Scale = FVector3f(Scale, Scale, bGrass ? Scale * 1.32f : Scale);
		}
		if (!bGrass)
		{
			Reader << Placement.Variant;
		}
		if (Placement.PositionMeters.ContainsNaN() || Placement.Scale.ContainsNaN()
			|| !FMath::IsFinite(Placement.YawDegrees) || Placement.Variant >= (bGravel ? 13 : (bChips ? 9 : 3)))
		{
			return false;
		}
	}
	return true;
}

bool FAcCanyonTier::Read(uint32 Landblock, FAcCanyonTile& OutTile) const
{
	const FEntry* Entry = Entries.Find(Landblock);
	if (!Entry)
	{
		return false;
	}
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	if (!File || int64(Entry->Offset) + Entry->Stored > File->TotalSize())
	{
		return false;
	}
	File->Seek(Entry->Offset);
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(Entry->Stored);
	File->Serialize(Compressed.GetData(), Compressed.Num());
	TArray<uint8> Raw;
	Raw.SetNumUninitialized(Entry->Raw);
	if (File->IsError() || !FCompression::UncompressMemory(NAME_Zlib, Raw.GetData(), Raw.Num(),
		Compressed.GetData(), Compressed.Num()))
	{
		return false;
	}
	FAcCanyonTile Tile;
	Tile.Paint.Append(Raw.GetData(), CanyonFieldTexels * 4);
	Tile.Banks.Append(Raw.GetData() + CanyonFieldTexels * 4, CanyonFieldTexels * 4);
	Tile.Weight.Append(Raw.GetData() + CanyonFieldTexels * 8, CanyonFieldTexels);
	FMemoryReader Reader(Raw);
	Reader.Seek(CanyonFieldBytes);
	for (uint8 Kind = 0; Kind <= static_cast<uint8>(EAcCanyonKind::Chips); ++Kind)
	{
		if (!ReadCanyonPlacements(Reader, static_cast<EAcCanyonKind>(Kind), Tile))
		{
			return false;
		}
	}
	uint32 Count = 0;
	Reader << Count;
	if (Reader.IsError() || int64(Count) * 28 != Reader.TotalSize() - Reader.Tell())
	{
		return false;
	}
	Tile.Plates.SetNum(Count);
	for (FAcCanyonPlate& Plate : Tile.Plates)
	{
		Reader << Plate.PositionMeters.X << Plate.PositionMeters.Y << Plate.RadiiMeters.X << Plate.RadiiMeters.Y
			<< Plate.RiseMeters << Plate.YawDegrees << Plate.Seed;
		if (Plate.PositionMeters.ContainsNaN() || Plate.RadiiMeters.ContainsNaN()
			|| !FMath::IsFinite(Plate.RiseMeters) || !FMath::IsFinite(Plate.YawDegrees))
		{
			return false;
		}
	}
	OutTile = MoveTemp(Tile);
	return true;
}

bool FAcCanyonTier::ReadFieldsWithBorder(uint32 Landblock, const FAcCanyonTile& Center, FAcCanyonTile& OutFields) const
{
	constexpr int32 Side = FAcCanyonTile::Resolution;
	constexpr int32 Border = 2;
	constexpr int32 Width = Side + 2 * Border;
	OutFields.Paint.SetNumZeroed(Width * Width * 4);
	OutFields.Banks.SetNumZeroed(Width * Width * 4);
	OutFields.Weight.SetNumZeroed(Width * Width);
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 BlockX = int32(Landblock >> 8) + Dx;
			const int32 BlockY = int32(Landblock & 255) - Dy;
			if (BlockX < 0 || BlockX >= 255 || BlockY < 0 || BlockY >= 255)
			{
				continue;
			}
			const uint32 Word = (BlockX << 8) | BlockY;
			if (!Contains(Word))
			{
				continue;
			}
			FAcCanyonTile Neighbor;
			if (Word != Landblock && !Read(Word, Neighbor))
			{
				return false;
			}
			const FAcCanyonTile& Tile = Word == Landblock ? Center : Neighbor;
			const int32 FirstX = FMath::Max(0, Border + Dx * Side);
			const int32 EndX = FMath::Min(Width, Border + (Dx + 1) * Side);
			const int32 FirstY = FMath::Max(0, Border + Dy * Side);
			const int32 EndY = FMath::Min(Width, Border + (Dy + 1) * Side);
			for (int32 Y = FirstY; Y < EndY; ++Y)
			{
				const int32 To = Y * Width + FirstX;
				const int32 From = (Y - Border - Dy * Side) * Side + FirstX - Border - Dx * Side;
				const int32 Texels = EndX - FirstX;
				FMemory::Memcpy(OutFields.Paint.GetData() + To * 4, Tile.Paint.GetData() + From * 4, Texels * 4);
				FMemory::Memcpy(OutFields.Banks.GetData() + To * 4, Tile.Banks.GetData() + From * 4, Texels * 4);
				FMemory::Memcpy(OutFields.Weight.GetData() + To, Tile.Weight.GetData() + From, Texels);
			}
		}
	}
	return true;
}
