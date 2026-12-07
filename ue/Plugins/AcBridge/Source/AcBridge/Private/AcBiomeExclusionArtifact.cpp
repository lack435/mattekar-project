#include "AcBiomeDressingArtifact.h"
#include "AcBiomeArtifactBinary.h"

#include "Containers/Set.h"

static bool ParseExclusionSections(
	TConstArrayView<uint8> Bytes,
	TStaticArray<AcBiomeDressingArtifactPrivate::FAcBiomeSection, 6>& OutSections,
	FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	if (Bytes.Num() < static_cast<int32>(CommonHeaderBytes) ||
		static_cast<uint64>(Bytes.Num()) > MaximumArtifactBytes)
	{
		Fail(OutError, TEXT("ACBX file length is invalid"));
		return false;
	}
	const uint8* Data = Bytes.GetData();
	if (ReadU32(Data) != AcbxMagic || ReadU16(Data + 4) != 1 || ReadU16(Data + 6) != 0 ||
		ReadU32(Data + 8) != CommonHeaderBytes || ReadU32(Data + 12) != 0 ||
		ReadU64(Data + 16) != static_cast<uint64>(Bytes.Num()) || ReadU16(Data + 24) != 6 ||
		ReadU16(Data + 26) != DirectoryBytes || ReadU32(Data + 28) != 1 ||
		ReadU64(Data + 32) != CommonHeaderBytes || ReadU64(Data + 328) != 0)
	{
		Fail(OutError, TEXT("ACBX header is invalid"));
		return false;
	}
	const uint64 DirectoryEnd = CommonHeaderBytes + 6ull * DirectoryBytes;
	uint64 Cursor = Align8(DirectoryEnd);
	if (!RangeFits(CommonHeaderBytes, 6ull * DirectoryBytes, Bytes.Num()) ||
		!IsZeroRange(Data + DirectoryEnd, Cursor - DirectoryEnd))
	{
		Fail(OutError, TEXT("ACBX directory is truncated or noncanonical"));
		return false;
	}
	static constexpr uint32 ExpectedRecordBytes[6]{
		ExclusionBlockBytes, ExclusionZoneBytes, ExclusionMaskBytes,
		ExclusionCellBytes, ExclusionNeighborBytes, 0u,
	};
	for (int32 Index = 0; Index < OutSections.Num(); ++Index)
	{
		const uint8* Entry = Data + CommonHeaderBytes + Index * DirectoryBytes;
		FAcBiomeSection& Section = OutSections[Index];
		Section.Kind = ReadU16(Entry);
		const uint16 Flags = ReadU16(Entry + 2);
		Section.Count = ReadU32(Entry + 4);
		Section.Offset = ReadU64(Entry + 8);
		Section.Bytes = ReadU64(Entry + 16);
		Section.RecordBytes = ReadU32(Entry + 24);
		const uint32 Reserved = ReadU32(Entry + 28);
		Section.Digest = ReadDigest(Entry + 32);
		if (Section.Kind != static_cast<uint16>(Index + 1) || Flags != RequiredSectionFlags ||
			Section.Count > MaximumSectionRecords || Section.Offset != Cursor ||
			Section.RecordBytes != ExpectedRecordBytes[Index] || Reserved != 0 ||
			!RangeFits(Section.Offset, Section.Bytes, Bytes.Num()) ||
			(Section.RecordBytes != 0 &&
				Section.Bytes != static_cast<uint64>(Section.Count) * Section.RecordBytes) ||
			HashBytes(Data + Section.Offset, Section.Bytes) != Section.Digest)
		{
			Fail(OutError, TEXT("ACBX section directory or payload is invalid"));
			return false;
		}
		const uint64 End = Section.Offset + Section.Bytes;
		Cursor = Align8(End);
		if (!RangeFits(End, Cursor - End, Bytes.Num()) ||
			!IsZeroRange(Data + End, Cursor - End))
		{
			Fail(OutError, TEXT("ACBX section padding is invalid"));
			return false;
		}
	}
	if (Cursor != static_cast<uint64>(Bytes.Num()))
	{
		Fail(OutError, TEXT("ACBX has trailing bytes"));
		return false;
	}
	return true;
}

static bool ValidExteriorWord(uint32 Word)
{
	return Word <= 0xFEFEu && (Word >> 8) <= 0xFEu && (Word & 0xFFu) <= 0xFEu;
}

TSharedPtr<const FAcBiomeExclusionArtifact, ESPMode::ThreadSafe>
FAcBiomeExclusionArtifact::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	OutError.Reset();
	TStaticArray<FAcBiomeSection, 6> Sections;
	if (!ParseExclusionSections(Bytes, Sections, OutError))
	{
		return nullptr;
	}
	TArray<FString> Keys;
	TArray<TArray<uint8>> KeyBytes;
	if (!ParseKeys(Bytes, Sections[5], Keys, KeyBytes, OutError, TEXT("ACBX")))
	{
		return nullptr;
	}
	TSharedRef<FAcBiomeExclusionArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeExclusionArtifact, ESPMode::ThreadSafe>();
	Result->Identities = ReadIdentities(Bytes.GetData());
	Result->ArtifactIdentity = HashBytes(Bytes.GetData(), Bytes.Num());
	if (Result->Identities.Source.IsZero() || Result->Identities.Input.IsZero() ||
		Result->Identities.Registry.IsZero() || Result->Identities.Bounds.IsZero() ||
		Result->Identities.Water.IsZero() || !Result->Identities.Exclusion.IsZero() ||
		Result->Identities.Classifier.IsZero() || Result->Identities.Recipe.IsZero() ||
		Result->Identities.Producer.IsZero())
	{
		Fail(OutError, TEXT("ACBX required identities or self-binding slot are invalid"));
		return nullptr;
	}

	const uint8* Data = Bytes.GetData();
	const FAcBiomeSection& BlockSection = Sections[0];
	const FAcBiomeSection& ZoneSection = Sections[1];
	const FAcBiomeSection& MaskSection = Sections[2];
	const FAcBiomeSection& CellSection = Sections[3];
	const FAcBiomeSection& NeighborSection = Sections[4];
	uint32 ZoneCursor = 0;
	uint32 MaskCursor = 0;
	uint32 PriorLandblock = 0;
	bool bHavePrior = false;
	for (uint32 Index = 0; Index < BlockSection.Count; ++Index)
	{
		const uint8* Row = Data + BlockSection.Offset + Index * ExclusionBlockBytes;
		const uint32 Landblock = ReadU32(Row);
		const uint32 Status = ReadU32(Row + 4);
		const uint32 ZoneStart = ReadU32(Row + 40);
		const uint32 ZoneCount = ReadU32(Row + 44);
		const uint32 MaskStart = ReadU32(Row + 48);
		const uint32 MaskCount = ReadU32(Row + 52);
		if (!ValidExteriorWord(Landblock) || Status < 1 || Status > 4 ||
			(bHavePrior && Landblock <= PriorLandblock) || ZoneStart != ZoneCursor ||
			MaskStart != MaskCursor || ZoneStart > ZoneSection.Count ||
			ZoneCount > ZoneSection.Count - ZoneStart || MaskStart > MaskSection.Count ||
			MaskCount > MaskSection.Count - MaskStart ||
			(Status == 3 && (ZoneCount != 0 || MaskCount != 0)))
		{
			Fail(OutError, TEXT("ACBX block order, status, or spans are invalid"));
			return nullptr;
		}
		uint8 WordBytes[4];
		for (int32 Byte = 0; Byte < 4; ++Byte) WordBytes[Byte] = static_cast<uint8>(Landblock >> (Byte * 8));
		const FAcBiomeDigest ExpectedId = DomainHash(
			"MattekarBiomeExclusionBlockV1",
			{DigestView(Result->Identities.Source), MakeArrayView(WordBytes, 4)});
		if (!(ReadDigest(Row + 8) == ExpectedId))
		{
			Fail(OutError, TEXT("ACBX block identity does not reproduce"));
			return nullptr;
		}
		for (uint32 ZoneIndex = ZoneStart; ZoneIndex < ZoneStart + ZoneCount; ++ZoneIndex)
		{
			const uint8* ZoneRow = Data + ZoneSection.Offset + ZoneIndex * ExclusionZoneBytes;
			if (ReadU32(ZoneRow) != Landblock)
			{
				Fail(OutError, TEXT("ACBX zone landblock does not match its owning block"));
				return nullptr;
			}
		}
		for (uint32 MaskIndex = MaskStart; MaskIndex < MaskStart + MaskCount; ++MaskIndex)
		{
			const uint8* MaskRow = Data + MaskSection.Offset + MaskIndex * ExclusionMaskBytes;
			if (ReadU32(MaskRow) != Landblock)
			{
				Fail(OutError, TEXT("ACBX mask landblock does not match its owning block"));
				return nullptr;
			}
		}
		TArray<uint8> DigestBasis;
		DigestBasis.Append(Data + ZoneSection.Offset + ZoneStart * ExclusionZoneBytes,
			static_cast<int32>(ZoneCount * ExclusionZoneBytes));
		DigestBasis.Append(Data + MaskSection.Offset + MaskStart * ExclusionMaskBytes,
			static_cast<int32>(MaskCount * ExclusionMaskBytes));
		if (!(ReadDigest(Row + 56) == HashBytes(DigestBasis.GetData(), DigestBasis.Num())))
		{
			Fail(OutError, TEXT("ACBX block digest does not reproduce"));
			return nullptr;
		}
		FAcBiomeExclusionBlock Block;
		Block.Landblock = Landblock;
		Block.Status = static_cast<EAcBiomeDressingBlockStatus>(Status);
		Result->Blocks.Add(Landblock, MoveTemp(Block));
		ZoneCursor += ZoneCount;
		MaskCursor += MaskCount;
		PriorLandblock = Landblock;
		bHavePrior = true;
	}
	if (ZoneCursor != ZoneSection.Count || MaskCursor != MaskSection.Count ||
		NeighborSection.Count != BlockSection.Count * 8u)
	{
		Fail(OutError, TEXT("ACBX block spans or neighbor denominator are incomplete"));
		return nullptr;
	}
	static constexpr int32 NeighborOffsets[8][2]{
		{-1, -1}, {-1, 0}, {-1, 1}, {0, -1},
		{0, 1}, {1, -1}, {1, 0}, {1, 1},
	};
	for (uint32 BlockIndex = 0; BlockIndex < BlockSection.Count; ++BlockIndex)
	{
		const uint8* BlockRow = Data + BlockSection.Offset + BlockIndex * ExclusionBlockBytes;
		const uint32 Center = ReadU32(BlockRow);
		const uint32 BlockStatus = ReadU32(BlockRow + 4);
		const int32 CenterX = static_cast<int32>(Center >> 8);
		const int32 CenterY = static_cast<int32>(Center & 0xFFu);
		bool bMissing = false;
		for (uint32 Ordinal = 0; Ordinal < 8; ++Ordinal)
		{
			const uint8* Row = Data + NeighborSection.Offset +
				(BlockIndex * 8u + Ordinal) * ExclusionNeighborBytes;
			const int32 NeighborX = CenterX + NeighborOffsets[Ordinal][0];
			const int32 NeighborY = CenterY + NeighborOffsets[Ordinal][1];
			const uint32 ExpectedNeighbor =
				(NeighborX < 0 || NeighborX > 0xFE || NeighborY < 0 || NeighborY > 0xFE)
				? 0xFFFFFFFFu
				: (static_cast<uint32>(NeighborX) << 8) | static_cast<uint32>(NeighborY);
			const uint32 Neighbor = ReadU32(Row + 4);
			const uint32 Status = ReadU32(Row + 8);
			if (ReadU32(Row) != Center || Neighbor != ExpectedNeighbor || Status < 1 || Status > 3 ||
				(ExpectedNeighbor == 0xFFFFFFFFu && Status != 2) ||
				(ExpectedNeighbor != 0xFFFFFFFFu && Status == 2))
			{
				Fail(OutError, TEXT("ACBX neighbor ring ordering or status is invalid"));
				return nullptr;
			}
			bMissing |= Status == 3;
			uint8 NeighborBytes[12];
			for (int32 Byte = 0; Byte < 4; ++Byte)
			{
				NeighborBytes[Byte] = static_cast<uint8>(Center >> (Byte * 8));
				NeighborBytes[4 + Byte] = static_cast<uint8>(Neighbor >> (Byte * 8));
				NeighborBytes[8 + Byte] = static_cast<uint8>(Status >> (Byte * 8));
			}
			const FAcBiomeDigest ExpectedDigest = DomainHash(
				"MattekarBiomeNeighborV1",
				{DigestView(Result->Identities.Source), MakeArrayView(NeighborBytes, 12)});
			if (!(ReadDigest(Row + 12) == ExpectedDigest))
			{
				Fail(OutError, TEXT("ACBX neighbor identity does not reproduce"));
				return nullptr;
			}
		}
		if (bMissing && BlockStatus != 3)
		{
			Fail(OutError, TEXT("ACBX missing neighbor does not force fail-empty state"));
			return nullptr;
		}
	}

	TArray<FAcBiomeExclusionCell> Cells;
	Cells.Reserve(static_cast<int32>(CellSection.Count));
	TSet<uint64> Coordinates;
	for (uint32 Index = 0; Index < CellSection.Count; ++Index)
	{
		const uint8* Row = Data + CellSection.Offset + Index * ExclusionCellBytes;
		FAcBiomeExclusionCell Cell;
		Cell.Landblock = ReadU32(Row);
		Cell.X = ReadU16(Row + 4);
		Cell.Y = ReadU16(Row + 6);
		Cell.ZoneIndex = ReadU32(Row + 8);
		Cell.ExclusionBits = ReadU32(Row + 12);
		Cell.WaterCoverage = ReadU32(Row + 16);
		Cell.Flags = ReadU32(Row + 20);
		const uint64 Coordinate = (static_cast<uint64>(Cell.Landblock) << 32) |
			(static_cast<uint64>(Cell.X) << 16) | Cell.Y;
		if (!Result->Blocks.Contains(Cell.Landblock) || Cell.X >= 8 || Cell.Y >= 8 ||
			Cell.ZoneIndex >= ZoneSection.Count || Cell.WaterCoverage > 255 ||
			(Cell.ExclusionBits & ~0x7Eu) != 0 || Coordinates.Contains(Coordinate))
		{
			Fail(OutError, TEXT("ACBX cell coordinates, values, or uniqueness are invalid"));
			return nullptr;
		}
		Coordinates.Add(Coordinate);
		Cells.Add(Cell);
	}

	uint32 CellCursor = 0;
	TSet<FAcBiomeDigest> ZoneIdentities;
	for (uint32 Index = 0; Index < ZoneSection.Count; ++Index)
	{
		const uint8* Row = Data + ZoneSection.Offset + Index * ExclusionZoneBytes;
		const uint32 Landblock = ReadU32(Row);
		const uint32 KeyIndex = ReadU32(Row + 36);
		const uint32 ProfileRevision = ReadU32(Row + 40);
		const uint32 Start = ReadU32(Row + 76);
		const uint32 Count = ReadU32(Row + 80);
		const uint32 Status = ReadU32(Row + 84);
		if (!Result->Blocks.Contains(Landblock) || KeyIndex >= static_cast<uint32>(Keys.Num()) ||
			ProfileRevision == 0 || Start != CellCursor || Count == 0 ||
			Start > CellSection.Count || Count > CellSection.Count - Start ||
			Status < 1 || Status > 4 || ReadU32(Row + 88) != 0)
		{
			Fail(OutError, TEXT("ACBX zone fields or cell span are invalid"));
			return nullptr;
		}
		for (uint32 CellIndex = Start; CellIndex < Start + Count; ++CellIndex)
		{
			if (Cells[CellIndex].Landblock != Landblock || Cells[CellIndex].ZoneIndex != Index ||
				(CellIndex > Start && (Cells[CellIndex - 1].Y > Cells[CellIndex].Y ||
					(Cells[CellIndex - 1].Y == Cells[CellIndex].Y && Cells[CellIndex - 1].X >= Cells[CellIndex].X))))
			{
				Fail(OutError, TEXT("ACBX zone cell membership or order is invalid"));
				return nullptr;
			}
		}
		const uint8* Span = Data + CellSection.Offset + Start * ExclusionCellBytes;
		const uint64 SpanBytes = static_cast<uint64>(Count) * ExclusionCellBytes;
		const FAcBiomeDigest CellDigest = HashBytes(Span, SpanBytes);
		if (!(ReadDigest(Row + 44) == CellDigest))
		{
			Fail(OutError, TEXT("ACBX zone cell digest is invalid"));
			return nullptr;
		}
		uint8 RevisionBytes[4];
		uint8 LandblockBytes[4];
		uint8 LowestBytes[8];
		for (int32 Byte = 0; Byte < 4; ++Byte)
		{
			RevisionBytes[Byte] = static_cast<uint8>(ProfileRevision >> (Byte * 8));
			LandblockBytes[Byte] = static_cast<uint8>(Landblock >> (Byte * 8));
			LowestBytes[Byte] = LandblockBytes[Byte];
		}
		const uint16 LowestX = Cells[Start].X;
		const uint16 LowestY = Cells[Start].Y;
		LowestBytes[4] = static_cast<uint8>(LowestX);
		LowestBytes[5] = static_cast<uint8>(LowestX >> 8);
		LowestBytes[6] = static_cast<uint8>(LowestY);
		LowestBytes[7] = static_cast<uint8>(LowestY >> 8);
		const FAcBiomeDigest ExpectedZone = DomainHash(
			"MattekarBiomeZoneV1",
			{DigestView(Result->Identities.Source), DigestView(Result->Identities.Classifier),
				MakeArrayView(RevisionBytes, 4), MakeArrayView(LandblockBytes, 4),
				MakeArrayView(LowestBytes, 8), MakeArrayView(KeyBytes[KeyIndex]),
				DigestView(CellDigest)});
		const FAcBiomeDigest ZoneIdentity = ReadDigest(Row + 4);
		if (!(ZoneIdentity == ExpectedZone) || ZoneIdentities.Contains(ZoneIdentity))
		{
			Fail(OutError, TEXT("ACBX zone identity does not reproduce uniquely"));
			return nullptr;
		}
		ZoneIdentities.Add(ZoneIdentity);
		for (uint32 CellIndex = Start; CellIndex < Start + Count; ++CellIndex)
		{
			Cells[CellIndex].ZoneId = ZoneIdentity;
			Result->Blocks[Landblock].Cells.Add(Cells[CellIndex]);
		}
		CellCursor += Count;
	}
	if (CellCursor != CellSection.Count)
	{
		Fail(OutError, TEXT("ACBX zones do not cover every cell"));
		return nullptr;
	}

	TSet<uint64> Provenance;
	for (uint32 Index = 0; Index < MaskSection.Count; ++Index)
	{
		const uint8* Row = Data + MaskSection.Offset + Index * ExclusionMaskBytes;
		const uint32 Landblock = ReadU32(Row);
		const uint32 MaskClass = ReadU32(Row + 4);
		const uint32 Disposition = ReadU32(Row + 8);
		const uint32 Start = ReadU32(Row + 44);
		const uint32 Count = ReadU32(Row + 48);
		if (!Result->Blocks.Contains(Landblock) || MaskClass < 1 || MaskClass > 6 ||
			Disposition > 1 || Count == 0 || Start > CellSection.Count ||
			Count > CellSection.Count - Start)
		{
			Fail(OutError, TEXT("ACBX mask fields or span are invalid"));
			return nullptr;
		}
		const FAcBiomeDigest SourceDigest = ReadDigest(Row + 12);
		const FAcBiomeDigest& ExpectedSource = (MaskClass == 3 || MaskClass == 4)
			? Result->Identities.Water : Result->Identities.Source;
		const uint8* Span = Data + CellSection.Offset + Start * ExclusionCellBytes;
		if (!(SourceDigest == ExpectedSource) ||
			!(ReadDigest(Row + 52) == HashBytes(Span, static_cast<uint64>(Count) * ExclusionCellBytes)))
		{
			Fail(OutError, TEXT("ACBX mask source or cell digest is invalid"));
			return nullptr;
		}
		for (uint32 CellIndex = Start; CellIndex < Start + Count; ++CellIndex)
		{
			if (Cells[CellIndex].Landblock != Landblock ||
				(Cells[CellIndex].ExclusionBits & (1u << MaskClass)) == 0)
			{
				Fail(OutError, TEXT("ACBX mask does not describe its cells"));
				return nullptr;
			}
			Provenance.Add((static_cast<uint64>(CellIndex) << 8) | MaskClass);
		}
	}
	for (uint32 CellIndex = 0; CellIndex < static_cast<uint32>(Cells.Num()); ++CellIndex)
	{
		for (uint32 MaskClass = 1; MaskClass <= 6; ++MaskClass)
		{
			if ((Cells[CellIndex].ExclusionBits & (1u << MaskClass)) != 0 &&
				!Provenance.Contains((static_cast<uint64>(CellIndex) << 8) | MaskClass))
			{
				Fail(OutError, TEXT("ACBX exclusion bit lacks mask provenance"));
				return nullptr;
			}
		}
	}
	return Result;
}

const FAcBiomeExclusionBlock* FAcBiomeExclusionArtifact::FindBlock(uint32 Landblock) const
{
	return Blocks.Find(Landblock);
}
