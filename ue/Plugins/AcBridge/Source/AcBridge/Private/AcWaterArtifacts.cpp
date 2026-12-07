#include "AcWaterArtifacts.h"
#include "AcWaterArtifactsInternal.h"

#include "Misc/Crc.h"

#include <openssl/sha.h>

namespace AcWaterArtifactsPrivate
{
static constexpr uint32 AcwmMagic = 0x4d574341u;
static constexpr uint32 AcwrMagic = 0x52574341u;
static constexpr uint32 MaximumRecords = 16'777'216u;
static constexpr uint32 MaximumRegistryRecords = 65'536u;
static constexpr uint32 MaximumSemanticKeyBytes = 255u;
static constexpr uint32 HeaderBytes = 208u;
static constexpr uint32 DirectoryBytes = 64u;
static constexpr uint32 MaskMetaBytes = 176u;
static constexpr uint32 MaskSampleBytes = 48u;
static constexpr uint32 RegistryEntryBytes = 140u;
static constexpr uint32 RegistryOverrideBytes = 164u;

uint16 ReadU16(const uint8* Data)
{
	return static_cast<uint16>(Data[0]) | static_cast<uint16>(Data[1] << 8);
}

uint32 ReadU32(const uint8* Data)
{
	return static_cast<uint32>(Data[0]) |
		(static_cast<uint32>(Data[1]) << 8) |
		(static_cast<uint32>(Data[2]) << 16) |
		(static_cast<uint32>(Data[3]) << 24);
}

int32 ReadI32(const uint8* Data)
{
	return static_cast<int32>(ReadU32(Data));
}

uint64 ReadU64(const uint8* Data)
{
	return static_cast<uint64>(ReadU32(Data)) |
		(static_cast<uint64>(ReadU32(Data + 4)) << 32);
}

FAcWaterDigest ReadDigest(const uint8* Data)
{
	FAcWaterDigest Result;
	FMemory::Memcpy(Result.Bytes.GetData(), Data, 32);
	return Result;
}

FAcWaterDigest HashBytes(const uint8* Data, uint64 Count)
{
	FAcWaterDigest Result;
	SHA256(Data, static_cast<size_t>(Count), Result.Bytes.GetData());
	return Result;
}

static uint64 Align8(uint64 Value)
{
	return (Value + 7u) & ~7ull;
}

static bool RangeFits(uint64 Offset, uint64 Count, uint64 Total)
{
	return Offset <= Total && Count <= Total - Offset;
}

static bool IsZero(const uint8* Data, uint64 Count)
{
	for (uint64 Index = 0; Index < Count; ++Index)
	{
		if (Data[Index] != 0)
		{
			return false;
		}
	}
	return true;
}

bool Fail(FString& Error, const TCHAR* Message)
{
	Error = Message;
	return false;
}

static FAcWaterArtifactIdentities ReadIdentities(const uint8* Data)
{
	FAcWaterArtifactIdentities Result;
	Result.Source = ReadDigest(Data + 40);
	Result.Registry = ReadDigest(Data + 72);
	Result.Classifier = ReadDigest(Data + 104);
	Result.Mesher = ReadDigest(Data + 136);
	Result.Recipe = ReadDigest(Data + 168);
	return Result;
}

template <uint32 SectionCount>
bool ParseEnvelope(
	TConstArrayView<uint8> Bytes, uint32 Magic,
	const uint32 (&Widths)[SectionCount], FSection (&Sections)[SectionCount],
	FAcWaterArtifactIdentities& OutIdentities, FString& OutError,
	bool bAllowRegistryIdentityZeros)
{
	if (Bytes.Num() < static_cast<int32>(HeaderBytes) ||
		static_cast<uint64>(Bytes.Num()) > MaximumFileBytes)
	{
		return Fail(OutError, TEXT("water artifact file length is invalid"));
	}
	const uint8* Data = Bytes.GetData();
	if (ReadU32(Data) != Magic || ReadU16(Data + 4) != 1 || ReadU16(Data + 6) != 0 ||
		ReadU32(Data + 8) != HeaderBytes || ReadU32(Data + 12) != 0 ||
		ReadU64(Data + 16) != static_cast<uint64>(Bytes.Num()) ||
		ReadU16(Data + 24) != SectionCount ||
		ReadU16(Data + 26) != DirectoryBytes || ReadU32(Data + 28) != 1 ||
		ReadU64(Data + 32) != HeaderBytes || ReadU64(Data + 200) != 0)
	{
		return Fail(OutError, TEXT("water artifact header is invalid"));
	}
	OutIdentities = ReadIdentities(Data);
	if (!bAllowRegistryIdentityZeros &&
		(OutIdentities.Source.IsZero() || OutIdentities.Registry.IsZero() ||
			OutIdentities.Classifier.IsZero() || OutIdentities.Mesher.IsZero() ||
			OutIdentities.Recipe.IsZero()))
	{
		return Fail(OutError, TEXT("water artifact required identity is zero"));
	}
	const uint64 DirectoryEnd = HeaderBytes + SectionCount * DirectoryBytes;
	uint64 Cursor = Align8(DirectoryEnd);
	if (!RangeFits(HeaderBytes, SectionCount * DirectoryBytes, Bytes.Num()) ||
		!IsZero(Data + DirectoryEnd, Cursor - DirectoryEnd))
	{
		return Fail(OutError, TEXT("water artifact directory is truncated or noncanonical"));
	}
	for (uint32 Index = 0; Index < SectionCount; ++Index)
	{
		const uint8* Entry = Data + HeaderBytes + Index * DirectoryBytes;
		FSection& Section = Sections[Index];
		Section.Count = ReadU32(Entry + 4);
		Section.Offset = ReadU64(Entry + 8);
		Section.Bytes = ReadU64(Entry + 16);
		Section.RecordBytes = ReadU32(Entry + 24);
		const bool bValidPayloadSize = Widths[Index] != 0
			? Section.Bytes == static_cast<uint64>(Section.Count) * Widths[Index]
			: Section.Bytes <= static_cast<uint64>(Section.Count) *
				(MaximumSemanticKeyBytes + sizeof(uint16));
		if (ReadU16(Entry) != Index + 1 || ReadU16(Entry + 2) != 1 ||
			Section.Count > MaximumRecords || Section.Offset != Cursor ||
			Section.RecordBytes != Widths[Index] || ReadU32(Entry + 28) != 0 ||
			!bValidPayloadSize ||
			!RangeFits(Section.Offset, Section.Bytes, Bytes.Num()) ||
			!(ReadDigest(Entry + 32) == HashBytes(Data + Section.Offset, Section.Bytes)))
		{
			return Fail(OutError, TEXT("water artifact section directory or digest is invalid"));
		}
		const uint64 End = Section.Offset + Section.Bytes;
		const uint64 NextCursor = Index + 1 < SectionCount ? Align8(End) : End;
		if (!RangeFits(End, NextCursor - End, Bytes.Num()) ||
			!IsZero(Data + End, NextCursor - End))
		{
			return Fail(OutError, TEXT("water artifact section padding is invalid"));
		}
		Cursor = NextCursor;
	}
	return Cursor == static_cast<uint64>(Bytes.Num()) ||
		Fail(OutError, TEXT("water artifact has trailing bytes"));
}

template bool ParseEnvelope<5>(
	TConstArrayView<uint8> Bytes, uint32 Magic, const uint32 (&Widths)[5], FSection (&Sections)[5],
	FAcWaterArtifactIdentities& OutIdentities, FString& OutError, bool bAllowRegistryIdentityZeros);
}

bool FAcWaterDigest::IsZero() const
{
	for (uint8 Byte : Bytes)
	{
		if (Byte != 0) return false;
	}
	return true;
}

bool FAcWaterDigest::operator==(const FAcWaterDigest& Other) const
{
	return FMemory::Memcmp(Bytes.GetData(), Other.Bytes.GetData(), Bytes.Num()) == 0;
}

bool FAcWaterDigest::operator<(const FAcWaterDigest& Other) const
{
	return FMemory::Memcmp(Bytes.GetData(), Other.Bytes.GetData(), Bytes.Num()) < 0;
}

uint32 GetTypeHash(const FAcWaterDigest& Digest)
{
	return FCrc::MemCrc32(Digest.Bytes.GetData(), Digest.Bytes.Num());
}

bool FAcWaterArtifactIdentities::operator==(const FAcWaterArtifactIdentities& Other) const
{
	return Source == Other.Source && Registry == Other.Registry &&
		Classifier == Other.Classifier && Mesher == Other.Mesher && Recipe == Other.Recipe;
}

TSharedPtr<const FAcWaterRegistryArtifact, ESPMode::ThreadSafe>
FAcWaterRegistryArtifact::Parse(
	TConstArrayView<uint8> AcwrBytes,
	const FAcWaterArtifactIdentities& LocalIdentities,
	FString& OutError)
{
	using namespace AcWaterArtifactsPrivate;
	OutError.Reset();
	static constexpr uint32 AcwrWidths[3]{0u, RegistryEntryBytes, RegistryOverrideBytes};
	FSection Sections[3];
	FAcWaterArtifactIdentities RegistryIdentities;
	if (!ParseEnvelope(
		AcwrBytes, AcwrMagic, AcwrWidths, Sections, RegistryIdentities, OutError, true))
	{
		return nullptr;
	}
	if (!RegistryIdentities.Source.IsZero() || !RegistryIdentities.Registry.IsZero() ||
		!RegistryIdentities.Mesher.IsZero() || RegistryIdentities.Classifier.IsZero() ||
		RegistryIdentities.Recipe.IsZero() ||
		!(RegistryIdentities.Classifier == LocalIdentities.Classifier) ||
		!(RegistryIdentities.Recipe == LocalIdentities.Recipe))
	{
		Fail(OutError, TEXT("ACWR identity header violates the base registry contract"));
		return nullptr;
	}
	const FAcWaterDigest ArtifactIdentity = HashBytes(AcwrBytes.GetData(), AcwrBytes.Num());
	if (!(ArtifactIdentity == LocalIdentities.Registry))
	{
		Fail(OutError, TEXT("local water artifacts do not bind the exact ACWR bytes"));
		return nullptr;
	}

	const FSection& KeySection = Sections[0];
	const FSection& EntrySection = Sections[1];
	const FSection& OverrideSection = Sections[2];
	if (KeySection.Count == 0 || KeySection.Count > MaximumRegistryRecords ||
		EntrySection.Count != KeySection.Count || OverrideSection.Count == 0 ||
		OverrideSection.Count > MaximumRegistryRecords)
	{
		Fail(OutError, TEXT("ACWR registry counts are invalid or exceed runtime caps"));
		return nullptr;
	}

	const uint8* Data = AcwrBytes.GetData();
	TArray<TArray<uint8>> Keys;
	Keys.Reserve(static_cast<int32>(KeySection.Count));
	uint64 KeyCursor = 0;
	TArray<uint8> PriorKey;
	for (uint32 Index = 0; Index < KeySection.Count; ++Index)
	{
		if (!RangeFits(KeyCursor, sizeof(uint16), KeySection.Bytes))
		{
			Fail(OutError, TEXT("ACWR semantic key length exceeds its section"));
			return nullptr;
		}
		const uint8* LengthData = Data + KeySection.Offset + KeyCursor;
		const uint16 Length = ReadU16(LengthData);
		KeyCursor += sizeof(uint16);
		if (Length == 0 || Length > MaximumSemanticKeyBytes ||
			!RangeFits(KeyCursor, Length, KeySection.Bytes))
		{
			Fail(OutError, TEXT("ACWR semantic key length is outside v1 bounds"));
			return nullptr;
		}
		TArray<uint8> Key;
		Key.Append(Data + KeySection.Offset + KeyCursor, Length);
		for (uint8 Byte : Key)
		{
			if (Byte > 0x7fu || (Byte >= 'A' && Byte <= 'Z'))
			{
				Fail(OutError, TEXT("ACWR semantic key is not canonical lowercase ASCII"));
				return nullptr;
			}
		}
		const int32 SharedLength = FMath::Min(PriorKey.Num(), Key.Num());
		const int32 KeyOrder = Index > 0
			? FMemory::Memcmp(PriorKey.GetData(), Key.GetData(), SharedLength)
			: -1;
		if (Index > 0 &&
			(KeyOrder > 0 || (KeyOrder == 0 && PriorKey.Num() >= Key.Num())))
		{
			Fail(OutError, TEXT("ACWR semantic key table is duplicated or unsorted"));
			return nullptr;
		}
		PriorKey = Key;
		Keys.Add(MoveTemp(Key));
		KeyCursor += Length;
	}
	if (KeyCursor != KeySection.Bytes)
	{
		Fail(OutError, TEXT("ACWR semantic key table has trailing bytes"));
		return nullptr;
	}

	for (uint32 Index = 0; Index < EntrySection.Count; ++Index)
	{
		const uint8* Row = Data + EntrySection.Offset +
			static_cast<uint64>(Index) * RegistryEntryBytes;
		const TArray<uint8>& Key = Keys[Index];
		const uint8 KeyKind = Row[36];
		const uint8 Disposition = Row[37];
		const uint8 SpecialFluid = Row[38];
		const uint8 Route = Row[39];
		const uint32 SourceId = ReadU32(Row + 40);
		bool bKeyMatchesKind = false;
		if (KeyKind == 1)
		{
			ANSICHAR Expected[11];
			const int32 ExpectedLength = FCStringAnsi::Snprintf(
				Expected, UE_ARRAY_COUNT(Expected), "terrain/%02x", SourceId);
			bKeyMatchesKind = SourceId <= 31u && Key.Num() == ExpectedLength &&
				FMemory::Memcmp(Key.GetData(), Expected, ExpectedLength) == 0;
		}
		else if (KeyKind == 2)
		{
			ANSICHAR Expected[25];
			const int32 ExpectedLength = FCStringAnsi::Snprintf(
				Expected, UE_ARRAY_COUNT(Expected), "envcell/surface/%08x", SourceId);
			bKeyMatchesKind = Key.Num() == ExpectedLength &&
				FMemory::Memcmp(Key.GetData(), Expected, ExpectedLength) == 0;
		}
		else if (KeyKind == 255)
		{
			bKeyMatchesKind = true;
		}
		const bool bValidEnums = Disposition <= 3 && SpecialFluid <= 3 && Route <= 1;
		const bool bValidRoute =
			(Disposition == 1 && SpecialFluid == 0 && Route == 1) ||
			(Disposition == 2 && SpecialFluid != 0 && Route == 0) ||
			(Disposition != 1 && Disposition != 2 &&
				(Disposition == 0 || SpecialFluid == 0) && Route == 0);
		if (ReadU32(Row) != Index || !(ReadDigest(Row + 4) == HashBytes(Key.GetData(), Key.Num())) ||
			!bKeyMatchesKind || !bValidEnums || !bValidRoute ||
			ReadDigest(Row + 44).IsZero() || ReadDigest(Row + 76).IsZero() ||
			ReadDigest(Row + 108).IsZero())
		{
			Fail(OutError, TEXT("ACWR registry entry is invalid or does not close over its key"));
			return nullptr;
		}
	}

	TMap<FAcWaterDigest, TSet<FAcWaterDigest>> OverrideComponentsByScope;
	for (uint32 Index = 0; Index < OverrideSection.Count; ++Index)
	{
		const uint8* Row = Data + OverrideSection.Offset +
			static_cast<uint64>(Index) * RegistryOverrideBytes;
		const FAcWaterDigest Scope = ReadDigest(Row);
		const FAcWaterDigest Component = ReadDigest(Row + 32);
		const uint8 SourceClass = Row[64];
		const uint8 TargetClass = Row[65];
		const uint8 EvidenceClass = Row[66];
		const uint8 bEnabled = Row[67];
		const bool bEvidenceValid = !Scope.IsZero() && !Component.IsZero() &&
			!ReadDigest(Row + 68).IsZero() && !ReadDigest(Row + 100).IsZero() &&
			!ReadDigest(Row + 132).IsZero();
		// The offline authority validator pins its synthetic P0 fixture and production
		// review sources. Runtime validation owns only the common structural shape.
		const bool bOverrideValid = SourceClass == 255 &&
			TargetClass >= 1 && TargetClass <= 5 && EvidenceClass == 4 && bEnabled == 1;
		if (!bEvidenceValid || !bOverrideValid)
		{
			Fail(OutError, TEXT("ACWR reviewed override is invalid"));
			return nullptr;
		}
		TSet<FAcWaterDigest>& Components = OverrideComponentsByScope.FindOrAdd(Scope);
		if (Components.Contains(Component))
		{
			Fail(OutError, TEXT("ACWR reviewed override is duplicated"));
			return nullptr;
		}
		Components.Add(Component);
	}

	TSharedRef<FAcWaterRegistryArtifact, ESPMode::ThreadSafe> Result =
		MakeShareable(new FAcWaterRegistryArtifact());
	Result->ArtifactIdentity = ArtifactIdentity;
	Result->SemanticKeyCount = static_cast<int32>(KeySection.Count);
	Result->EntryCount = static_cast<int32>(EntrySection.Count);
	Result->OverrideCount = static_cast<int32>(OverrideSection.Count);
	return Result;
}

const FAcWaterTilePayload* FAcWaterArtifactPair::FindTile(const FAcWaterDigest& TileId) const
{
	return Tiles.Find(TileId);
}

const FAcWaterOwnershipRegionV1* FAcWaterArtifactPair::FindOwnershipRegion(
	const FAcWaterDigest& RegionId) const
{
	const int32* Index = OwnershipRegionIndices.Find(RegionId);
	return Index != nullptr ? &OwnershipRegions[*Index] : nullptr;
}

void FAcWaterArtifactPair::GetTileIds(TArray<FAcWaterDigest>& OutTileIds) const
{
	Tiles.GetKeys(OutTileIds);
	OutTileIds.Sort();
}

TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe>
FAcWaterMaskArtifact::Parse(
	const FAcWaterArtifactPair& Index, TConstArrayView<uint8> AcwmBytes,
	FString& OutError)
{
	using namespace AcWaterArtifactsPrivate;
	OutError.Reset();
	static constexpr uint32 AcwmWidths[2]{MaskMetaBytes, MaskSampleBytes};
	FSection Sections[2];
	FAcWaterArtifactIdentities Identities;
	if (!ParseEnvelope(AcwmBytes, AcwmMagic, AcwmWidths, Sections, Identities, OutError))
	{
		return nullptr;
	}
	if (!(Identities == Index.GetIdentities()))
	{
		Fail(OutError, TEXT("ACWM identity header disagrees with the validated ACWB index"));
		return nullptr;
	}
	const TArray<FAcWaterOwnershipRegionV1>& OwnershipRegions =
		Index.GetOwnershipRegions();
	const FSection& MetaSection = Sections[0];
	const FSection& SampleSection = Sections[1];
	if (MetaSection.Count != static_cast<uint32>(OwnershipRegions.Num()))
	{
		Fail(OutError, TEXT("ACWM must contain one mask record per ACWB ownership region"));
		return nullptr;
	}

	TSharedRef<FAcWaterMaskArtifact, ESPMode::ThreadSafe> Result =
		MakeShareable(new FAcWaterMaskArtifact());
	Result->ArtifactIdentity = HashBytes(AcwmBytes.GetData(), AcwmBytes.Num());
	Result->Regions.Reserve(OwnershipRegions.Num());
	const uint8* Data = AcwmBytes.GetData();
	uint32 SampleCursor = 0;
	for (uint32 IndexValue = 0; IndexValue < MetaSection.Count; ++IndexValue)
	{
		const FAcWaterOwnershipRegionV1& Ownership = OwnershipRegions[IndexValue];
		const uint8* Meta = Data + MetaSection.Offset +
			static_cast<uint64>(IndexValue) * MaskMetaBytes;
		// SourceLandblock is ACWB/ACWM provenance. Routing deliberately keys from the
		// validated absolute bounds; the strict P0 fixture decouples these values.
		const uint32 SourceLandblock = ReadU32(Meta + 96);
		const uint32 GridSide = ReadU32(Meta + 100);
		const uint32 FirstSample = ReadU32(Meta + 108);
		const int32 MinimumXcm = ReadI32(Meta + 112);
		const int32 MinimumYcm = ReadI32(Meta + 116);
		const int32 MaximumXcm = ReadI32(Meta + 120);
		const int32 MaximumYcm = ReadI32(Meta + 124);
		const uint32 SampleCount = ReadU32(Meta + 128);
		const uint32 IsoLow = ReadU32(Meta + 132);
		const uint32 IsoHigh = ReadU32(Meta + 136);
		const uint32 BankBandCm = ReadU32(Meta + 140);
		if (!(ReadDigest(Meta) == Ownership.RegionId) ||
			!(ReadDigest(Meta + 32) == Ownership.BodyId) ||
			!(ReadDigest(Meta + 64) == Ownership.TileId) ||
			SourceLandblock != Ownership.SourceLandblock || GridSide == 0 || GridSide > 128u ||
			ReadU32(Meta + 104) != 1 || FirstSample != SampleCursor ||
			FirstSample != Ownership.FirstSample ||
			SampleCount != GridSide * GridSide || SampleCount > 16384u ||
			MinimumXcm >= MaximumXcm || MinimumYcm >= MaximumYcm ||
			IsoLow > IsoHigh || IsoHigh > 255u || BankBandCm > 19200u ||
			FirstSample > SampleSection.Count ||
			SampleCount > SampleSection.Count - FirstSample)
		{
			Fail(OutError, TEXT("ACWM region metadata is invalid or disagrees with ACWB"));
			return nullptr;
		}
		const uint8* Samples = Data + SampleSection.Offset +
			static_cast<uint64>(FirstSample) * MaskSampleBytes;
		const uint64 SampleBytes = static_cast<uint64>(SampleCount) * MaskSampleBytes;
		if (!(ReadDigest(Meta + 144) == HashBytes(Samples, SampleBytes)) ||
			!(ReadDigest(Meta + 144) == Ownership.MaskDigest))
		{
			Fail(OutError, TEXT("ACWM sample digest disagrees with ACWB"));
			return nullptr;
		}

		FAcWaterMaskRegionV1 Region;
		Region.RegionId = Ownership.RegionId;
		Region.BodyId = Ownership.BodyId;
		Region.SourceLandblock = SourceLandblock;
		Region.GridSide = GridSide;
		Region.MinimumXcm = MinimumXcm;
		Region.MinimumYcm = MinimumYcm;
		Region.MaximumXcm = MaximumXcm;
		Region.MaximumYcm = MaximumYcm;
		Region.BankBandCm = BankBandCm;
		Region.Coverage.Init(0, static_cast<int32>(SampleCount));
		Region.Validity.Init(0, static_cast<int32>(SampleCount));
		Region.RouteBoundary.Init(0, static_cast<int32>(SampleCount));
		Region.Bank.Init(0, static_cast<int32>(SampleCount));
		Region.ShoreBand.Init(255, static_cast<int32>(SampleCount));
		// ADR 0031 P4B: shore foam quantizes over the effective range (<= this region's bank band)
		// so foam never extends past the source band; 800 cm is the fixed near-shore foam range.
		const int64 ShoreFoamRangeCm = 800;
		const int64 EffectiveRangeCm =
			FMath::Max<int64>(1, FMath::Min<int64>(ShoreFoamRangeCm, BankBandCm));
		TArray<uint8> SeenCoordinates;
		SeenCoordinates.Init(0, static_cast<int32>(SampleCount));
		uint64 PriorSampleKey = 0;
		bool bHavePriorSample = false;
		for (uint32 SampleIndex = 0; SampleIndex < SampleCount; ++SampleIndex)
		{
			const uint8* Sample = Samples + static_cast<uint64>(SampleIndex) * MaskSampleBytes;
			const uint64 SampleKey = ReadU64(Sample);
			const uint16 X = ReadU16(Sample + 8);
			const uint16 Y = ReadU16(Sample + 10);
			const uint8 bValid = Sample[12];
			const uint8 Coverage = Sample[13];
			const uint8 bBank = Sample[14];
			const uint8 bRouteBoundary = Sample[15];
			const int32 ShoreDistanceCm = ReadI32(Sample + 16);
			const uint32 CoordinateIndex = static_cast<uint32>(Y) * GridSide + X;
			const uint32 CoverageDisposition = ReadU32(Sample + 32);
			if (X >= GridSide || Y >= GridSide || SeenCoordinates[CoordinateIndex] != 0 ||
				(bHavePriorSample && SampleKey <= PriorSampleKey) || bValid > 1 || bBank > 1 ||
				bRouteBoundary > 1 || ReadU32(Sample + 20) != Ownership.BodyIndex ||
				ReadU32(Sample + 24) != Ownership.RegionIndex ||
				ReadU32(Sample + 28) != Ownership.TileIndex ||
				ReadU32(Sample + 40) != 0 || ReadU32(Sample + 44) != 0 ||
				(!bValid && (Coverage != 0 || bBank != 0 || bRouteBoundary != 0 ||
					CoverageDisposition != 255u)) ||
				(bValid && CoverageDisposition != 1u) ||
				bBank != static_cast<uint8>(bValid && ShoreDistanceCm >= 0 &&
					static_cast<uint32>(ShoreDistanceCm) <= BankBandCm))
			{
				Fail(OutError, TEXT("ACWM sample routing fields are invalid or noncanonical"));
				return nullptr;
			}
			SeenCoordinates[CoordinateIndex] = 1;
			Region.Coverage[CoordinateIndex] = Coverage;
			Region.Validity[CoordinateIndex] = bValid;
			Region.RouteBoundary[CoordinateIndex] = bRouteBoundary;
			Region.Bank[CoordinateIndex] = bBank;
			// ADR 0031 P4B: negative (land-side/outside) -> 255 (no foam); positive-inside maps up
			// toward 255 over the effective range. int64-widened to avoid int32 overflow.
			Region.ShoreBand[CoordinateIndex] = ShoreDistanceCm < 0
				? static_cast<uint8>(255)
				: static_cast<uint8>(FMath::Clamp<int64>(
					static_cast<int64>(ShoreDistanceCm) * 255 / EffectiveRangeCm, 0, 255));
			PriorSampleKey = SampleKey;
			bHavePriorSample = true;
		}
		constexpr int32 LandblockCm = 19200;
		if (MinimumXcm < 0 || MinimumYcm < 0 ||
			MinimumXcm % LandblockCm != 0 || MinimumYcm % LandblockCm != 0)
		{
			Fail(OutError, TEXT("ACWM region bounds are not landblock aligned"));
			return nullptr;
		}
		const int32 BoundBlockX = MinimumXcm / LandblockCm;
		const int32 BoundBlockY = MinimumYcm / LandblockCm;
		if (BoundBlockX > 0xfe || BoundBlockY > 0xfe ||
			MaximumXcm - MinimumXcm != LandblockCm ||
			MaximumYcm - MinimumYcm != LandblockCm)
		{
			Fail(OutError, TEXT("ACWM region bounds exceed one valid landblock"));
			return nullptr;
		}
		const uint32 BoundLandblock = static_cast<uint32>((BoundBlockX << 8) | BoundBlockY);
		if (Result->RegionByLandblock.Contains(BoundLandblock))
		{
			Fail(OutError, TEXT("ACWM assigns multiple ownership regions to one landblock"));
			return nullptr;
		}
		Region.BoundLandblock = BoundLandblock;
		Result->RegionById.Add(Region.RegionId, Result->Regions.Num());
		Result->RegionByLandblock.Add(BoundLandblock, Result->Regions.Num());
		Result->Regions.Add(MoveTemp(Region));
		SampleCursor += SampleCount;
	}
	if (SampleCursor != SampleSection.Count)
	{
		Fail(OutError, TEXT("ACWM sample rows are not an exact region partition"));
		return nullptr;
	}
	return Result;
}

bool FAcWaterMaskArtifact::ContainsRegion(const FAcWaterDigest& RegionId) const
{
	return FindRegion(RegionId) != nullptr;
}

void FAcWaterMaskArtifact::GetRegionIds(TArray<FAcWaterDigest>& OutRegionIds) const
{
	OutRegionIds.Reset(Regions.Num());
	for (const FAcWaterMaskRegionV1& Region : Regions)
	{
		OutRegionIds.Add(Region.RegionId);
	}
}

const FAcWaterMaskRegionV1* FAcWaterMaskArtifact::FindRegion(
	const FAcWaterDigest& RegionId) const
{
	const int32* RegionIndex = RegionById.Find(RegionId);
	return RegionIndex != nullptr ? &Regions[*RegionIndex] : nullptr;
}

const FAcWaterMaskRegionV1* FAcWaterMaskArtifact::FindRegionByLandblock(
	uint32 BoundLandblock) const
{
	const int32* RegionIndex = RegionByLandblock.Find(BoundLandblock);
	return RegionIndex != nullptr ? &Regions[*RegionIndex] : nullptr;
}

bool FAcWaterMaskArtifact::ResolveOwnershipRegion(
	const FVector& AbsoluteUePositionCm, FAcWaterDigest& OutRegionId) const
{
	OutRegionId = {};
	const double AcXcm = AbsoluteUePositionCm.X;
	const double AcYcm = -AbsoluteUePositionCm.Y;
	constexpr double LandblockCm = 19200.0;
	const int32 BlockX = FMath::FloorToInt(AcXcm / LandblockCm);
	const int32 BlockY = FMath::FloorToInt(AcYcm / LandblockCm);
	if (BlockX < 0 || BlockX > 0xfe || BlockY < 0 || BlockY > 0xfe)
	{
		return false;
	}
	const uint32 Landblock = static_cast<uint32>((BlockX << 8) | BlockY);
	const int32* RegionIndex = RegionByLandblock.Find(Landblock);
	if (RegionIndex == nullptr)
	{
		return false;
	}
	const FAcWaterMaskRegionV1& Region = Regions[*RegionIndex];
	if (AcXcm < Region.MinimumXcm || AcXcm >= Region.MaximumXcm ||
		AcYcm < Region.MinimumYcm || AcYcm >= Region.MaximumYcm)
	{
		return false;
	}
	const int32 X = FMath::Clamp(FMath::FloorToInt(
		(AcXcm - Region.MinimumXcm) * Region.GridSide /
		static_cast<double>(Region.MaximumXcm - Region.MinimumXcm)),
		0, static_cast<int32>(Region.GridSide) - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(
		(AcYcm - Region.MinimumYcm) * Region.GridSide /
		static_cast<double>(Region.MaximumYcm - Region.MinimumYcm)),
		0, static_cast<int32>(Region.GridSide) - 1);
	const int32 CoordinateIndex = Y * static_cast<int32>(Region.GridSide) + X;
	if (Region.Validity[CoordinateIndex] == 0 || Region.Coverage[CoordinateIndex] == 0)
	{
		return false;
	}
	OutRegionId = Region.RegionId;
	return true;
}

bool FAcWaterMaskArtifact::SampleRegion(
	const FAcWaterDigest& RegionId, const FVector& AbsoluteUePositionCm,
	uint8& OutCoverage, uint8& OutValidity, uint8& OutBank) const
{
	using namespace AcWaterArtifactsPrivate;
	OutCoverage = 0;
	OutValidity = 0;
	OutBank = 1;
	const int32* RegionIndex = RegionById.Find(RegionId);
	if (RegionIndex == nullptr)
	{
		return false;
	}
	const FAcWaterMaskRegionV1& Region = Regions[*RegionIndex];
	const double AcXcm = AbsoluteUePositionCm.X;
	const double AcYcm = -AbsoluteUePositionCm.Y;
	if (AcXcm < Region.MinimumXcm || AcXcm >= Region.MaximumXcm ||
		AcYcm < Region.MinimumYcm || AcYcm >= Region.MaximumYcm)
	{
		return false;
	}
	const int32 GridSide = static_cast<int32>(Region.GridSide);
	const int32 X = FMath::Clamp(FMath::FloorToInt(
		(AcXcm - Region.MinimumXcm) * Region.GridSide /
		static_cast<double>(Region.MaximumXcm - Region.MinimumXcm)),
		0, GridSide - 1);
	const int32 Y = FMath::Clamp(FMath::FloorToInt(
		(AcYcm - Region.MinimumYcm) * Region.GridSide /
		static_cast<double>(Region.MaximumYcm - Region.MinimumYcm)),
		0, GridSide - 1);
	// Conservative bilinear neighbourhood: MIN coverage, AND validity, OR bank over the sampled
	// cell and its +X/+Y/+XY neighbours (clamped at the grid edge). Fail-closed: a sub-cell shore,
	// mixed-coverage, or bank boundary yields non-full coverage, cleared validity, or a set bank.
	uint8 Coverage = 255;
	uint8 Validity = 1;
	uint8 Bank = 0;
	for (int32 Dy = 0; Dy <= 1; ++Dy)
	{
		for (int32 Dx = 0; Dx <= 1; ++Dx)
		{
			const int32 Sx = FMath::Min(X + Dx, GridSide - 1);
			const int32 Sy = FMath::Min(Y + Dy, GridSide - 1);
			const int32 Index = Sy * GridSide + Sx;
			Coverage = FMath::Min<uint8>(Coverage, Region.Coverage[Index]);
			Validity = Validity & Region.Validity[Index];
			Bank = Bank | Region.Bank[Index];
		}
	}
	OutCoverage = Coverage;
	OutValidity = Validity;
	OutBank = Bank;
	return true;
}

TSharedPtr<const FAcWaterArtifactGroup, ESPMode::ThreadSafe>
FAcWaterArtifactGroup::Parse(
	TConstArrayView<uint8> AcwrBytes,
	TConstArrayView<uint8> AcwbBytes,
	TConstArrayView<uint8> AcwtBytes,
	TConstArrayView<uint8> AcwmBytes,
	FString& OutError)
{
	using namespace AcWaterArtifactsPrivate;
	OutError.Reset();
	// Keep this guard before every parser. Automation covers the exact boundary through
	// ExceedsStagingByteCap without allocating a 512 MiB test buffer.
	if (ExceedsStagingByteCap(
			static_cast<uint64>(AcwrBytes.Num()), static_cast<uint64>(AcwbBytes.Num()),
			static_cast<uint64>(AcwtBytes.Num()), static_cast<uint64>(AcwmBytes.Num())))
	{
		Fail(OutError, TEXT("water artifact group exceeds the staging-byte cap"));
		return nullptr;
	}
	TSharedPtr<const FAcWaterArtifactPair, ESPMode::ThreadSafe> IndexAndTiles =
		FAcWaterArtifactPair::Parse(AcwbBytes, AcwtBytes, OutError);
	if (!IndexAndTiles)
	{
		return nullptr;
	}
	TSharedPtr<const FAcWaterRegistryArtifact, ESPMode::ThreadSafe> Registry =
		FAcWaterRegistryArtifact::Parse(AcwrBytes, IndexAndTiles->GetIdentities(), OutError);
	if (!Registry)
	{
		return nullptr;
	}
	TSharedPtr<const FAcWaterMaskArtifact, ESPMode::ThreadSafe> Mask =
		FAcWaterMaskArtifact::Parse(*IndexAndTiles, AcwmBytes, OutError);
	if (!Mask)
	{
		return nullptr;
	}

	TSharedRef<FAcWaterArtifactGroup, ESPMode::ThreadSafe> Result =
		MakeShareable(new FAcWaterArtifactGroup());
	Result->Registry = MoveTemp(Registry);
	Result->IndexAndTiles = MoveTemp(IndexAndTiles);
	Result->Mask = MoveTemp(Mask);
	return Result;
}

bool FAcWaterArtifactGroup::ExceedsStagingByteCap(
	uint64 AcwrBytes, uint64 AcwbBytes, uint64 AcwtBytes, uint64 AcwmBytes)
{
	return AcwrBytes + AcwbBytes + AcwtBytes + AcwmBytes > MaximumGroupBytes;
}

bool FAcWaterTileStagePlanner::Build(
	const FAcWaterArtifactGroup& Artifacts,
	TConstArrayView<FAcWaterDigest> RequestedTiles,
	FAcWaterTileStagePlan& OutPlan, FString& OutError)
{
	using namespace AcWaterArtifactsPrivate;
	OutError.Reset();
	OutPlan = {};
	if (RequestedTiles.Num() > MaximumPendingTiles)
	{
		return Fail(OutError, TEXT("water tile plan exceeds the pending-tile cap"));
	}
	FAcWaterDigest Prior;
	bool bHavePrior = false;
	FAcWaterTileStagePlan Candidate;
	const FAcWaterArtifactPair& IndexAndTiles = Artifacts.GetIndexAndTiles();
	Candidate.AcwrArtifactIdentity = Artifacts.GetRegistry().GetArtifactIdentity();
	Candidate.AcwbArtifactIdentity = IndexAndTiles.GetAcwbArtifactIdentity();
	Candidate.AcwtArtifactIdentity = IndexAndTiles.GetAcwtArtifactIdentity();
	Candidate.AcwmArtifactIdentity = Artifacts.GetMask().GetArtifactIdentity();
	for (const FAcWaterDigest& TileId : RequestedTiles)
	{
		if (bHavePrior && !(Prior < TileId))
		{
			return Fail(OutError, TEXT("water tile requests are duplicated or noncanonical"));
		}
		const FAcWaterTilePayload* Payload = IndexAndTiles.FindTile(TileId);
		if (!Payload)
		{
			return Fail(OutError, TEXT("water tile request is absent from the validated index"));
		}
		if (Payload->TotalBytes() > MaximumAsyncBytes - Candidate.AsyncBytes)
		{
			return Fail(OutError, TEXT("water tile plan exceeds the async-byte cap"));
		}
		Candidate.Tiles.Add(*Payload);
		Candidate.AsyncBytes += Payload->TotalBytes();
		Prior = TileId;
		bHavePrior = true;
	}
	OutPlan = MoveTemp(Candidate);
	return true;
}
