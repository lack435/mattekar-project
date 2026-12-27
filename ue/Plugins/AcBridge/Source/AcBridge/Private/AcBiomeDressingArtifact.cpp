#include "AcBiomeDressingArtifact.h"
#include "AcBiomeArtifactBinary.h"
#include "Containers/Set.h"

#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

static constexpr uint32 AcbdMagic =
	static_cast<uint32>('A') |
	(static_cast<uint32>('C') << 8) |
	(static_cast<uint32>('B') << 16) |
	(static_cast<uint32>('D') << 24);

static void AppendU16(TArray<uint8>& Out, uint16 Value)
{
	Out.Add(static_cast<uint8>(Value));
	Out.Add(static_cast<uint8>(Value >> 8));
}

static void AppendU32(TArray<uint8>& Out, uint32 Value)
{
	Out.Add(static_cast<uint8>(Value));
	Out.Add(static_cast<uint8>(Value >> 8));
	Out.Add(static_cast<uint8>(Value >> 16));
	Out.Add(static_cast<uint8>(Value >> 24));
}

static void AppendU64(TArray<uint8>& Out, uint64 Value)
{
	AppendU32(Out, static_cast<uint32>(Value));
	AppendU32(Out, static_cast<uint32>(Value >> 32));
}

static FAcBiomeDigest PlacementKeyFromRow(
	const uint8* Row, TConstArrayView<uint8> ProfileKey, TConstArrayView<uint8> SpeciesKey)
{
	using namespace AcBiomeDressingArtifactPrivate;
	TArray<uint8> Preimage;
	Preimage.Reserve(176 + ProfileKey.Num() + SpeciesKey.Num());
	Preimage.Append(Row, 64);
	AppendU32(Preimage, ReadU32(Row + 64));
	AppendU32(Preimage, ReadU32(Row + 68));
	AppendU32(Preimage, ReadU32(Row + 72));
	AppendU32(Preimage, ReadU32(Row + 76));
	AppendU16(Preimage, ReadU16(Row + 80));
	AppendU64(Preimage, ReadU64(Row + 84));
	AppendU16(Preimage, static_cast<uint16>(ProfileKey.Num()));
	Preimage.Append(ProfileKey.GetData(), ProfileKey.Num());
	AppendU16(Preimage, static_cast<uint16>(SpeciesKey.Num()));
	Preimage.Append(SpeciesKey.GetData(), SpeciesKey.Num());
	for (uint32 Offset : {100u, 104u, 108u, 112u})
	{
		AppendU32(Preimage, ReadU32(Row + Offset));
	}
	for (uint32 Offset : {116u, 118u, 120u})
	{
		AppendU16(Preimage, ReadU16(Row + Offset));
	}
	for (uint32 Offset : {124u, 128u, 132u, 136u, 140u})
	{
		AppendU32(Preimage, ReadU32(Row + Offset));
	}
	static constexpr ANSICHAR Domain[] = "MattekarBiomePlacementV1";
	FAcBiomeDigest Result;
	SHA256_CTX Context{};
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, sizeof(Domain));
	SHA256_Update(&Context, Preimage.GetData(), Preimage.Num());
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

static FAcBiomeDigest DomainHashTwo(
	const ANSICHAR* Domain, TConstArrayView<uint8> First, TConstArrayView<uint8> Second)
{
	using namespace AcBiomeDressingArtifactPrivate;
	FAcBiomeDigest Result;
	SHA256_CTX Context{};
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain) + 1);
	for (TConstArrayView<uint8> Part : {First, Second})
	{
		HashUpdateU32(Context, static_cast<uint32>(Part.Num()));
		SHA256_Update(&Context, Part.GetData(), static_cast<size_t>(Part.Num()));
	}
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

static FAcBiomeDigest PlacementQualityRank(const FAcBiomeDigest& PlacementKey)
{
	static constexpr ANSICHAR Domain[] = "MattekarBiomeQualityRankV1";
	FAcBiomeDigest Result;
	SHA256_CTX Context{};
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, sizeof(Domain));
	SHA256_Update(&Context, PlacementKey.Bytes.GetData(), PlacementKey.Bytes.Num());
	SHA256_Final(Result.Bytes.GetData(), &Context);
	return Result;
}

static float PlacementVariation(const FAcBiomeDigest& PlacementKey)
{
	using namespace AcBiomeDressingArtifactPrivate;
	static constexpr ANSICHAR Domain[] = "MattekarBiomeVariationV1";
	SHA256_CTX Context{};
	FAcBiomeDigest Digest;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Domain, sizeof(Domain));
	SHA256_Update(&Context, PlacementKey.Bytes.GetData(), PlacementKey.Bytes.Num());
	SHA256_Final(Digest.Bytes.GetData(), &Context);
	const uint32 Low24 = ReadU32(Digest.Bytes.GetData()) & 0x00FFFFFFu;
	return static_cast<float>(static_cast<double>(Low24) / 16777215.0);
}

static bool ParseSections(
	TConstArrayView<uint8> Bytes,
	TStaticArray<AcBiomeDressingArtifactPrivate::FAcBiomeSection, 4>& OutSections,
	FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	if (Bytes.Num() < static_cast<int32>(CommonHeaderBytes) ||
		static_cast<uint64>(Bytes.Num()) > MaximumArtifactBytes)
	{
		Fail(OutError, TEXT("ACBD file length is invalid"));
		return false;
	}
	const uint8* Data = Bytes.GetData();
	if (ReadU32(Data) != AcbdMagic || ReadU16(Data + 4) != 1 ||
		ReadU16(Data + 6) != 0 || ReadU32(Data + 8) != CommonHeaderBytes ||
		ReadU32(Data + 12) != 0 || ReadU64(Data + 16) != static_cast<uint64>(Bytes.Num()) ||
		ReadU16(Data + 24) != 4 || ReadU16(Data + 26) != DirectoryBytes ||
		ReadU32(Data + 28) != 1 || ReadU64(Data + 32) != CommonHeaderBytes ||
		ReadU64(Data + 328) != 0)
	{
		Fail(OutError, TEXT("ACBD header is invalid"));
		return false;
	}
	const uint64 DirectoryEnd = CommonHeaderBytes + 4ull * DirectoryBytes;
	uint64 Cursor = Align8(DirectoryEnd);
	if (!RangeFits(CommonHeaderBytes, 4ull * DirectoryBytes, Bytes.Num()) ||
		!IsZeroRange(Data + DirectoryEnd, Cursor - DirectoryEnd))
	{
		Fail(OutError, TEXT("ACBD directory is truncated or noncanonical"));
		return false;
	}
	static constexpr uint32 ExpectedRecordBytes[4]{
		DressingBlockBytes, PlacementRecordBytes, 0u, CoverageRecordBytes,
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
		if (Section.Kind != static_cast<uint16>(Index + 1) ||
			Flags != RequiredSectionFlags || Section.Count > MaximumSectionRecords ||
			Section.Offset != Cursor || Section.RecordBytes != ExpectedRecordBytes[Index] ||
			Reserved != 0 || !RangeFits(Section.Offset, Section.Bytes, Bytes.Num()) ||
			(Section.RecordBytes != 0 &&
				Section.Bytes != static_cast<uint64>(Section.Count) * Section.RecordBytes) ||
			HashBytes(Data + Section.Offset, Section.Bytes) != Section.Digest)
		{
			Fail(OutError, TEXT("ACBD section directory or payload is invalid"));
			return false;
		}
		const uint64 End = Section.Offset + Section.Bytes;
		Cursor = Align8(End);
		if (!RangeFits(End, Cursor - End, Bytes.Num()) ||
			!IsZeroRange(Data + End, Cursor - End))
		{
			Fail(OutError, TEXT("ACBD section padding is invalid"));
			return false;
		}
	}
	if (Cursor != static_cast<uint64>(Bytes.Num()))
	{
		Fail(OutError, TEXT("ACBD has trailing bytes"));
		return false;
	}
	return true;
}

static bool PlacementLess(
	const FAcBiomeDressingPlacement& Left, const FAcBiomeDressingPlacement& Right)
{
	if (!(Left.ZoneId == Right.ZoneId))
	{
		return Left.ZoneId < Right.ZoneId;
	}
	if (Left.Layer != Right.Layer)
	{
		return static_cast<uint8>(Left.Layer) < static_cast<uint8>(Right.Layer);
	}
	const int32 SpeciesCompare = Left.SpeciesKey.Compare(Right.SpeciesKey, ESearchCase::CaseSensitive);
	return SpeciesCompare != 0 ? SpeciesCompare < 0 : Left.PlacementKey < Right.PlacementKey;
}

TSharedPtr<const FAcBiomeDressingArtifact, ESPMode::ThreadSafe>
FAcBiomeDressingArtifact::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	using namespace AcBiomeDressingArtifactPrivate;
	OutError.Reset();
	TStaticArray<FAcBiomeSection, 4> Sections;
	if (!ParseSections(Bytes, Sections, OutError))
	{
		return nullptr;
	}
	TArray<FString> Keys;
	TArray<TArray<uint8>> KeyBytes;
	if (!ParseKeys(Bytes, Sections[2], Keys, KeyBytes, OutError))
	{
		return nullptr;
	}

	TSharedRef<FAcBiomeDressingArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeDressingArtifact, ESPMode::ThreadSafe>();
	Result->Identities = ReadIdentities(Bytes.GetData());
	Result->SourceIdentity = Result->Identities.Source;
	Result->ExclusionIdentity = Result->Identities.Exclusion;
	if (Result->SourceIdentity.IsZero() || Result->ExclusionIdentity.IsZero())
	{
		Fail(OutError, TEXT("ACBD required source or exclusion identity is zero"));
		return nullptr;
	}

	const FAcBiomeSection& PlacementSection = Sections[1];
	TArray<FAcBiomeDressingPlacement> Placements;
	Placements.Reserve(static_cast<int32>(PlacementSection.Count));
	TSet<FAcBiomeDigest> SeenPlacementKeys;
	for (uint32 Index = 0; Index < PlacementSection.Count; ++Index)
	{
		const uint8* Row = Bytes.GetData() + PlacementSection.Offset +
			static_cast<uint64>(Index) * PlacementRecordBytes;
		const uint32 ProfileIndex = ReadU32(Row + 92);
		const uint32 SpeciesIndex = ReadU32(Row + 96);
		const uint32 Layer = ReadU32(Row + 68);
		const uint32 Response = ReadU32(Row + 208);
		const int16 PitchTurnI16 = ReadI16(Row + 118);
		const int16 RollTurnI16 = ReadI16(Row + 120);
		if (ReadDigest(Row) != Result->SourceIdentity || ProfileIndex >= static_cast<uint32>(Keys.Num()) ||
			SpeciesIndex >= static_cast<uint32>(Keys.Num()) || (Layer != 1 && Layer != 2) ||
			Response > 2 || ReadU16(Row + 82) != 0 || ReadU16(Row + 122) != 0 ||
			!AcBiomePlacementContract::SurfaceTiltValid(Keys[SpeciesIndex], PitchTurnI16, RollTurnI16) ||
			ReadU32(Row + 112) == 0)
		{
			Fail(OutError, TEXT("ACBD placement fields are unsupported or invalid"));
			return nullptr;
		}
		FAcBiomeDressingPlacement& Placement = Placements.AddDefaulted_GetRef();
		Placement.ZoneId = ReadDigest(Row + 32);
		Placement.Landblock = ReadU32(Row + 64);
		Placement.Layer = static_cast<EAcBiomeDressingLayer>(Layer);
		Placement.CandidateCellX = ReadU32(Row + 72);
		Placement.CandidateCellY = ReadU32(Row + 76);
		Placement.ProfileKey = Keys[ProfileIndex];
		Placement.SpeciesKey = Keys[SpeciesIndex];
		Placement.LocalXcm = ReadI32(Row + 100);
		Placement.LocalYcm = ReadI32(Row + 104);
		Placement.LocalZcm = ReadI32(Row + 108);
		Placement.ScaleQ16_16 = ReadU32(Row + 112);
		Placement.YawTurnI16 = ReadI16(Row + 116);
		Placement.PitchTurnI16 = PitchTurnI16;
		Placement.RollTurnI16 = RollTurnI16;
		Placement.PlacementKey = ReadDigest(Row + 144);
		Placement.QualityRank = ReadDigest(Row + 176);
		Placement.ResponseClass = static_cast<EAcBiomeResponseClass>(Response);
		Placement.Flags = ReadU32(Row + 212);
		Placement.SchemaRevision = ReadU32(Row + 140);
		if (!AcBiomePlacementContract::FlagsValid(Placement.Flags, Placement.Layer) ||
            !AcBiomePlacementContract::TownScopeValid(Placement.Flags, ReadU32(Row + 140),
                Placement.Landblock, Placement.SpeciesKey))
		{
			Fail(OutError, TEXT("ACBD placement flags are unsupported or inconsistent"));
			return nullptr;
		}
		Placement.Variation01 = PlacementVariation(Placement.PlacementKey);
		if (!(PlacementKeyFromRow(Row, KeyBytes[ProfileIndex], KeyBytes[SpeciesIndex]) ==
				Placement.PlacementKey) ||
			!(PlacementQualityRank(Placement.PlacementKey) == Placement.QualityRank))
		{
			Fail(OutError, TEXT("ACBD placement identity or quality rank does not reproduce"));
			return nullptr;
		}
		if (SeenPlacementKeys.Contains(Placement.PlacementKey))
		{
			Fail(OutError, TEXT("ACBD placement identity is duplicated"));
			return nullptr;
		}
		SeenPlacementKeys.Add(Placement.PlacementKey);
	}

	const FAcBiomeSection& BlockSection = Sections[0];
	const FAcBiomeSection& CoverageSection = Sections[3];
	if (BlockSection.Count != CoverageSection.Count)
	{
		Fail(OutError, TEXT("ACBD block and coverage counts disagree"));
		return nullptr;
	}
	uint32 PlacementCursor = 0;
	uint32 PriorLandblock = 0;
	for (uint32 Index = 0; Index < BlockSection.Count; ++Index)
	{
		const uint8* BlockRow = Bytes.GetData() + BlockSection.Offset +
			static_cast<uint64>(Index) * DressingBlockBytes;
		const uint8* CoverageRow = Bytes.GetData() + CoverageSection.Offset +
			static_cast<uint64>(Index) * CoverageRecordBytes;
		const uint32 Landblock = ReadU32(BlockRow);
		const uint32 Status = ReadU32(BlockRow + 4);
		const uint32 Start = ReadU32(BlockRow + 40);
		const uint32 Count = ReadU32(BlockRow + 44);
		const bool bLandblockOutsideExteriorGrid = Landblock > 0xFFFFu ||
			(Landblock & 0xFFu) == 0xFFu || ((Landblock >> 8) & 0xFFu) == 0xFFu;
		if (bLandblockOutsideExteriorGrid ||
			(Index > 0 && Landblock <= PriorLandblock) || Status < 1 || Status > 4 ||
			Start != PlacementCursor || PlacementCursor > static_cast<uint32>(Placements.Num()) ||
			Count > static_cast<uint32>(Placements.Num()) - PlacementCursor ||
			ReadU32(BlockRow + 48) != Index || ReadU32(BlockRow + 52) != 0 ||
			ReadU32(CoverageRow) != Landblock || ReadU32(CoverageRow + 28) != 0 ||
			(Status == 4 && Count != 0))
		{
			Fail(OutError, TEXT("ACBD block span or status is invalid"));
			return nullptr;
		}
		uint8 LandblockBytes[4]{
			static_cast<uint8>(Landblock), static_cast<uint8>(Landblock >> 8),
			static_cast<uint8>(Landblock >> 16), static_cast<uint8>(Landblock >> 24),
		};
		const FAcBiomeDigest ExpectedBlockId = DomainHashTwo(
			"MattekarBiomeDressingBlockV1",
			TConstArrayView<uint8>(Result->SourceIdentity.Bytes.GetData(), 32),
			TConstArrayView<uint8>(LandblockBytes, 4));
		const uint64 SpanOffset = PlacementSection.Offset +
			static_cast<uint64>(Start) * PlacementRecordBytes;
		const uint64 SpanBytes = static_cast<uint64>(Count) * PlacementRecordBytes;
		if (!(ReadDigest(BlockRow + 8) == ExpectedBlockId) ||
			!(ReadDigest(BlockRow + 56) == HashBytes(Bytes.GetData() + SpanOffset, SpanBytes)))
		{
			Fail(OutError, TEXT("ACBD block identity or digest is invalid"));
			return nullptr;
		}
		FAcBiomeDressingBlock Block;
		Block.Landblock = Landblock;
		Block.Status = static_cast<EAcBiomeDressingBlockStatus>(Status);
		Block.Placements.Append(Placements.GetData() + Start, static_cast<int32>(Count));
		for (int32 PlacementIndex = 0; PlacementIndex < Block.Placements.Num(); ++PlacementIndex)
		{
			const FAcBiomeDressingPlacement& Placement = Block.Placements[PlacementIndex];
			if (Placement.Landblock != Landblock ||
				(PlacementIndex > 0 && PlacementLess(Placement, Block.Placements[PlacementIndex - 1])))
			{
				Fail(OutError, TEXT("ACBD placement span is not canonical for its block"));
				return nullptr;
			}
		}
		uint32 MicroCount = 0;
		for (const FAcBiomeDressingPlacement& Placement : Block.Placements)
		{
			MicroCount += Placement.Layer == EAcBiomeDressingLayer::Micro ? 1u : 0u;
		}
		const uint32 MesoCount = Count - MicroCount;
		const uint64 AccountedCandidates = static_cast<uint64>(ReadU32(CoverageRow + 8)) +
			ReadU32(CoverageRow + 12) + ReadU32(CoverageRow + 16) + ReadU32(CoverageRow + 20);
		if (ReadU32(CoverageRow + 4) != AccountedCandidates ||
			ReadU32(CoverageRow + 12) != MicroCount || ReadU32(CoverageRow + 16) != MesoCount ||
			ReadU32(CoverageRow + 24) != (Status == 4 ? 1u : 0u))
		{
			Fail(OutError, TEXT("ACBD coverage does not conserve its block"));
			return nullptr;
		}
		Result->Blocks.Add(Landblock, MoveTemp(Block));
		PlacementCursor += Count;
		PriorLandblock = Landblock;
	}
	if (PlacementCursor != static_cast<uint32>(Placements.Num()))
	{
		Fail(OutError, TEXT("ACBD block spans do not cover every placement"));
		return nullptr;
	}
	Result->PlacementCount = Placements.Num();
	return Result;
}

const FAcBiomeDressingBlock* FAcBiomeDressingArtifact::FindBlock(uint32 Landblock) const
{
	return Blocks.Find(Landblock);
}

void FAcBiomeDressingArtifact::GetLandblocks(TArray<uint32>& OutLandblocks) const
{
	Blocks.GetKeys(OutLandblocks);
	OutLandblocks.Sort();
}

bool FAcBiomeDressingArtifact::ValidateSpeciesCoverage(
	TConstArrayView<FString> BoundSpeciesKeys,
	bool bRemasteredOnlyAdmitted,
	int32 MaximumLandblocks,
	int32 MaximumPlacements,
	FString& OutError,
	FAcBiomeUnboundSpeciesSummary* OutUnbound) const
{
	using namespace AcBiomeDressingArtifactPrivate;
	OutError.Reset();
	if (OutUnbound)
	{
		*OutUnbound = FAcBiomeUnboundSpeciesSummary{};
	}
	if (MaximumLandblocks <= 0 || MaximumPlacements <= 0 ||
		Blocks.Num() > MaximumLandblocks || PlacementCount > MaximumPlacements)
	{
		OutError = TEXT("ACBD provider coverage exceeds the bounded validation budget");
		return false;
	}
	TSet<FString> BoundSpecies;
	for (const FString& SpeciesKey : BoundSpeciesKeys)
	{
		if (SpeciesKey.IsEmpty() || BoundSpecies.Contains(SpeciesKey))
		{
			OutError = TEXT("biome provider species keys are empty or duplicated");
			return false;
		}
		BoundSpecies.Add(SpeciesKey);
	}
	FAcBiomeUnboundSpeciesSummary LocalUnbound;
	int32 VisitedPlacements = 0;
	for (const TPair<uint32, FAcBiomeDressingBlock>& Pair : Blocks)
	{
		for (const FAcBiomeDressingPlacement& Placement : Pair.Value.Placements)
		{
			if (++VisitedPlacements > MaximumPlacements)
			{
				OutError = TEXT("ACBD provider coverage exceeded its placement budget");
				return false;
			}
			if (!AcBiomePlacementContract::IsAdmitted(
					Placement.Flags, bRemasteredOnlyAdmitted))
			{
				continue;
			}
			++LocalUnbound.AdmittedPlacementCount;
			if (!BoundSpecies.Contains(Placement.SpeciesKey))
			{
				++LocalUnbound.DroppedPlacementCount;
				++LocalUnbound.PlacementCountsBySpecies.FindOrAdd(Placement.SpeciesKey);
			}
		}
	}
	if (VisitedPlacements != PlacementCount)
	{
		OutError = TEXT("ACBD provider coverage did not visit every parsed placement");
		return false;
	}
	if (LocalUnbound.AdmittedPlacementCount > 0 &&
		LocalUnbound.DroppedPlacementCount == LocalUnbound.AdmittedPlacementCount)
	{
		TArray<FString> SortedUnbound;
		LocalUnbound.PlacementCountsBySpecies.GetKeys(SortedUnbound);
		SortedUnbound.Sort();
		OutError = FString::Printf(
			TEXT("biome provider binds none of the %d admitted placements (%d unbound species, first: %s)"),
			LocalUnbound.AdmittedPlacementCount,
			SortedUnbound.Num(),
			SortedUnbound.IsEmpty() ? TEXT("<none>") : *SortedUnbound[0]);
		if (OutUnbound)
		{
			*OutUnbound = MoveTemp(LocalUnbound);
		}
		return false;
	}
	if (OutUnbound)
	{
		*OutUnbound = MoveTemp(LocalUnbound);
	}
	return true;
}
