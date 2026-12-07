#include "AcBiomeFamilyDressingArtifact.h"
#include "AcBridgeLog.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr uint32 AcbkMagic =
		static_cast<uint32>('A') | (static_cast<uint32>('C') << 8) |
		(static_cast<uint32>('B') << 16) | (static_cast<uint32>('K') << 24);
	constexpr uint32 AcbkVersion = 1;
	constexpr uint32 AcbkKnownFlags = AcBiomePlacementFlags::KnownMask;

	uint16 AcbkReadU16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) | static_cast<uint16>(Data[1]) << 8;
	}

	uint32 AcbkReadU32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) | static_cast<uint32>(Data[1]) << 8 |
			static_cast<uint32>(Data[2]) << 16 | static_cast<uint32>(Data[3]) << 24;
	}

	int32 AcbkReadI32(const uint8* Data) { return static_cast<int32>(AcbkReadU32(Data)); }

	uint64 AcbkReadU64(const uint8* Data)
	{
		return static_cast<uint64>(AcbkReadU32(Data)) |
			static_cast<uint64>(AcbkReadU32(Data + 4)) << 32;
	}

	FAcBiomeDigest AcbkReadDigest(const uint8* Data)
	{
		FAcBiomeDigest Result;
		FMemory::Memcpy(Result.Bytes.GetData(), Data, Result.Bytes.Num());
		return Result;
	}

	FAcBiomeDigest AcbkHashBytes(const uint8* Data, uint64 Bytes)
	{
		FAcBiomeDigest Result;
		if (Bytes <= static_cast<uint64>(MAX_int32))
		{
			SHA256(Data, static_cast<size_t>(Bytes), Result.Bytes.GetData());
		}
		return Result;
	}

	void AcbkHashU32(SHA256_CTX& Context, uint32 Value)
	{
		const uint8 Bytes[4]{
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24),
		};
		SHA256_Update(&Context, Bytes, sizeof(Bytes));
	}

	/** contracts._domain_hash: sha256(domain + NUL, then u32 length-prefixed parts). */
	FAcBiomeDigest AcbkDomainHash(const ANSICHAR* Domain,
		std::initializer_list<TConstArrayView<uint8>> Parts)
	{
		SHA256_CTX Context;
		FAcBiomeDigest Result;
		SHA256_Init(&Context);
		SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain) + 1);
		for (const TConstArrayView<uint8> Part : Parts)
		{
			AcbkHashU32(Context, static_cast<uint32>(Part.Num()));
			if (!Part.IsEmpty()) { SHA256_Update(&Context, Part.GetData(), Part.Num()); }
		}
		SHA256_Final(Result.Bytes.GetData(), &Context);
		return Result;
	}

	TConstArrayView<uint8> AcbkDigestView(const FAcBiomeDigest& Digest)
	{
		return MakeArrayView(Digest.Bytes.GetData(), Digest.Bytes.Num());
	}

	bool AcbkRangeFits(uint64 Offset, uint64 Count, uint64 Total)
	{
		return Offset <= Total && Count <= Total - Offset;
	}

	bool AcbkHashFile(IFileHandle& File, uint64 FileBytes, FAcBiomeDigest& OutDigest)
	{
		SHA256_CTX Context;
		SHA256_Init(&Context);
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(8 * 1024 * 1024);
		if (!File.Seek(0))
		{
			return false;
		}
		uint64 Remaining = FileBytes;
		while (Remaining > 0)
		{
			const int64 Chunk = static_cast<int64>(FMath::Min<uint64>(Remaining, Buffer.Num()));
			if (!File.Read(Buffer.GetData(), Chunk))
			{
				return false;
			}
			SHA256_Update(&Context, Buffer.GetData(), static_cast<size_t>(Chunk));
			Remaining -= static_cast<uint64>(Chunk);
		}
		SHA256_Final(OutDigest.Bytes.GetData(), &Context);
		return true;
	}

	/** A u8-length-prefixed, non-empty ASCII string; advances Cursor. */
	bool AcbkReadString(const uint8* Data, uint32 Bytes, uint32& Cursor, FString& OutValue)
	{
		if (Cursor >= Bytes)
		{
			return false;
		}
		const uint32 Length = Data[Cursor++];
		if (Length == 0 || Cursor + Length > Bytes)
		{
			return false;
		}
		OutValue.Reset(Length);
		for (uint32 Index = 0; Index < Length; ++Index)
		{
			const uint8 Char = Data[Cursor + Index];
			if (Char < 0x20 || Char > 0x7E)
			{
				return false;
			}
			OutValue.AppendChar(static_cast<TCHAR>(Char));
		}
		Cursor += Length;
		return true;
	}
}

const TCHAR* const FAcBiomeFamilyDressingArtifact::KnownFamilies[5] = {
	TEXT("family/desert"), TEXT("family/obsidian"), TEXT("family/snow"),
	TEXT("family/swamp"), TEXT("family/temperate"),
};

FAcBiomeFamilyDressingArtifact::~FAcBiomeFamilyDressingArtifact() = default;

bool FAcBiomeFamilyDressingArtifact::ReadHeader(
	const uint8* Data, uint64 AvailableBytes, FHeader& OutHeader, FString& OutError)
{
	if (AvailableBytes < HeaderBytes)
	{
		OutError = TEXT("ACBK is truncated");
		return false;
	}
	const uint32 Magic = AcbkReadU32(Data);
	const uint32 Version = AcbkReadU32(Data + 4);
	const uint32 DeclaredHeaderBytes = AcbkReadU32(Data + 8);
	OutHeader.FileBytes = AcbkReadU64(Data + 12);
	OutHeader.OriginWord = AcbkReadU32(Data + 20);
	OutHeader.Side = AcbkReadU16(Data + 24);
	OutHeader.BlockCount = AcbkReadU32(Data + 26);
	const uint32 DeclaredEntryBytes = AcbkReadU32(Data + 30);
	const uint32 TableOffset = AcbkReadU32(Data + 34);
	OutHeader.TableBytes = AcbkReadU32(Data + 38);
	OutHeader.PayloadOffset = AcbkReadU64(Data + 42);
	OutHeader.SourceDigest = AcbkReadDigest(Data + 50);
	OutHeader.SceneryDigest = AcbkReadDigest(Data + 82);
	OutHeader.TerrainDigest = AcbkReadDigest(Data + 114);
	OutHeader.ClassifierDigest = AcbkReadDigest(Data + 146);
	OutHeader.RecipeDigest = AcbkReadDigest(Data + 178);
	OutHeader.PayloadDigest = AcbkReadDigest(Data + 210);
	const uint32 OriginX = OutHeader.OriginWord >> 8;
	const uint32 OriginY = OutHeader.OriginWord & 0xFF;
	if (Magic != AcbkMagic || Version != AcbkVersion || DeclaredHeaderBytes != HeaderBytes ||
		OutHeader.Side == 0 || OutHeader.Side > WorldSide || OutHeader.OriginWord > 0xFEFE ||
		OriginX + OutHeader.Side > WorldSide || OriginY + OutHeader.Side > WorldSide ||
		OutHeader.BlockCount != static_cast<uint32>(OutHeader.Side) * OutHeader.Side ||
		DeclaredEntryBytes != EntryBytes || TableOffset != HeaderBytes ||
		OutHeader.TableBytes == 0 || OutHeader.TableBytes > MaximumTableBytes ||
		OutHeader.SourceDigest == FAcBiomeDigest{} || OutHeader.SceneryDigest == FAcBiomeDigest{} ||
		OutHeader.TerrainDigest == FAcBiomeDigest{} || OutHeader.ClassifierDigest == FAcBiomeDigest{} ||
		OutHeader.RecipeDigest == FAcBiomeDigest{} ||
		OutHeader.PayloadOffset != HeaderBytes + static_cast<uint64>(OutHeader.TableBytes) +
			static_cast<uint64>(OutHeader.BlockCount) * EntryBytes ||
		OutHeader.PayloadOffset > OutHeader.FileBytes)
	{
		OutError = TEXT("ACBK header is invalid");
		return false;
	}
	return true;
}

bool FAcBiomeFamilyDressingArtifact::ReadTable(const uint8* Data, uint32 Bytes, FString& OutError)
{
	uint32 Cursor = 0;
	const auto Fail = [&OutError]()
	{
		OutError = TEXT("ACBK kit or species table is invalid");
		return false;
	};
	if (Bytes < 2)
	{
		return Fail();
	}
	const uint32 KitCount = AcbkReadU16(Data);
	Cursor = 2;
	Kits.Reset(KitCount);
	for (uint32 Index = 0; Index < KitCount; ++Index)
	{
		FAcBiomeFamilyDressingKit Kit;
		if (!AcbkReadString(Data, Bytes, Cursor, Kit.Key) ||
			!AcbkReadString(Data, Bytes, Cursor, Kit.Family) || Cursor + 4 > Bytes)
		{
			return Fail();
		}
		bool bKnownFamily = false;
		for (const TCHAR* Family : KnownFamilies)
		{
			bKnownFamily |= Kit.Family.Equals(Family, ESearchCase::CaseSensitive);
		}
		if (!bKnownFamily)
		{
			return Fail();
		}
		Kit.RecipeRevision = AcbkReadU32(Data + Cursor);
		Cursor += 4;
		Kits.Add(MoveTemp(Kit));
	}
	if (Cursor + 2 > Bytes)
	{
		return Fail();
	}
	const uint32 SpeciesCount = AcbkReadU16(Data + Cursor);
	Cursor += 2;
	Species.Reset(SpeciesCount);
	for (uint32 Index = 0; Index < SpeciesCount; ++Index)
	{
		FAcBiomeFamilyDressingSpecies Row;
		if (!AcbkReadString(Data, Bytes, Cursor, Row.Key) || Cursor + 8 > Bytes)
		{
			return Fail();
		}
		const uint8 Layer = Data[Cursor];
		const uint8 Response = Data[Cursor + 1];
		Row.Alignment = Data[Cursor + 2];
		const uint8 Reserved = Data[Cursor + 3];
		Row.Flags = AcbkReadU32(Data + Cursor + 4);
		Cursor += 8;
		if ((Layer != static_cast<uint8>(EAcBiomeDressingLayer::Micro) &&
				Layer != static_cast<uint8>(EAcBiomeDressingLayer::Meso)) ||
			Response > static_cast<uint8>(EAcBiomeResponseClass::MesoPlacement) ||
			(Row.Alignment != AlignUpright && Row.Alignment != AlignSurface) || Reserved ||
			(Row.Flags & ~AcbkKnownFlags) != 0 ||
			!AcBiomePlacementContract::FlagsValid(Row.Flags, static_cast<EAcBiomeDressingLayer>(Layer)))
		{
			return Fail();
		}
		Row.Layer = static_cast<EAcBiomeDressingLayer>(Layer);
		Row.ResponseClass = static_cast<EAcBiomeResponseClass>(Response);
		Species.Add(MoveTemp(Row));
	}
	if (Cursor != Bytes)
	{
		return Fail();
	}
	TSet<FString> Seen;
	for (const FAcBiomeFamilyDressingKit& Kit : Kits)
	{
		bool bAlready = false;
		Seen.Add(Kit.Key, &bAlready);
		if (bAlready) { return Fail(); }
	}
	Seen.Reset();
	for (const FAcBiomeFamilyDressingSpecies& Row : Species)
	{
		bool bAlready = false;
		Seen.Add(Row.Key, &bAlready);
		if (bAlready) { return Fail(); }
	}
	return true;
}

bool FAcBiomeFamilyDressingArtifact::ReadDirectory(
	const uint8* DirectoryData, const FHeader& Header, FString& OutError)
{
	const uint64 PayloadBytes = Header.FileBytes - Header.PayloadOffset;
	uint32 PreviousWord = 0;
	uint64 ExpectedOffset = 0;
	Directory.Reserve(Header.BlockCount);
	for (uint32 Index = 0; Index < Header.BlockCount; ++Index)
	{
		const uint8* Row = DirectoryData + static_cast<uint64>(Index) * EntryBytes;
		const uint32 Word = AcbkReadU32(Row);
		FDirectoryEntry Entry;
		Entry.BaseZcm = AcbkReadI32(Row + 4);
		Entry.RecordCount = AcbkReadU32(Row + 8);
		Entry.PayloadOffset = AcbkReadU32(Row + 12);
		Entry.PayloadBytes = AcbkReadU32(Row + 16);
		Entry.Flags = AcbkReadU32(Row + 20);
		Entry.Digest = AcbkReadDigest(Row + 24);
		const uint64 Reserved = AcbkReadU64(Row + 56);
		const uint32 WordX = Word >> 8;
		const uint32 WordY = Word & 0xFF;
		if ((Index != 0 && Word <= PreviousWord) || Word > 0xFEFE ||
			WordX < (Header.OriginWord >> 8) || WordX >= (Header.OriginWord >> 8) + Header.Side ||
			WordY < (Header.OriginWord & 0xFF) || WordY >= (Header.OriginWord & 0xFF) + Header.Side ||
			(Entry.Flags != EntryComplete && Entry.Flags != EntryIncomplete) || Reserved ||
			(Entry.Flags == EntryIncomplete && Entry.RecordCount != 0) ||
			Entry.RecordCount > MaximumRecordsPerBlock ||
			// base_z + any u16 delta must stay an int32 (LocalZcm); Python parse() checks the same.
			Entry.BaseZcm > MAX_int32 - 0xFFFF ||
			Entry.PayloadOffset != ExpectedOffset ||
			Entry.PayloadBytes != SurfaceFrameBytes + static_cast<uint64>(Entry.RecordCount) * RecordBytes ||
			!AcbkRangeFits(Entry.PayloadOffset, Entry.PayloadBytes, PayloadBytes))
		{
			OutError = TEXT("ACBK block directory is noncanonical");
			return false;
		}
		PreviousWord = Word;
		ExpectedOffset = static_cast<uint64>(Entry.PayloadOffset) + Entry.PayloadBytes;
		PlacementCount += Entry.RecordCount;
		if (Entry.Flags == EntryComplete)
		{
			++CompleteBlockCount;
		}
		Directory.Add(Word, Entry);
	}
	if (ExpectedOffset != PayloadBytes)
	{
		OutError = TEXT("ACBK payload has trailing bytes");
		return false;
	}
	return true;
}

bool FAcBiomeFamilyDressingArtifact::VerifyBlockPayload(
	uint32 Word, const FDirectoryEntry& Entry, const uint8* Payload,
	FAcBiomeFamilyDressingBlock& OutBlock, FString& OutError) const
{
	uint8 Prefix[12];
	FMemory::Memcpy(Prefix, &Word, 4);
	FMemory::Memcpy(Prefix + 4, &Entry.BaseZcm, 4);
	FMemory::Memcpy(Prefix + 8, &Entry.RecordCount, 4);
	SHA256_CTX Context;
	FAcBiomeDigest Digest;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Prefix, sizeof(Prefix));
	SHA256_Update(&Context, Payload, Entry.PayloadBytes);
	SHA256_Final(Digest.Bytes.GetData(), &Context);
	if (Digest != Entry.Digest)
	{
		OutError = TEXT("ACBK block digest is invalid");
		return false;
	}
	const uint8* Records = Payload + SurfaceFrameBytes;
	uint64 PreviousKey = 0;
	for (uint32 Index = 0; Index < Entry.RecordCount; ++Index)
	{
		const uint8* Record = Records + static_cast<uint64>(Index) * RecordBytes;
		const uint32 Kit = Record[0];
		const uint32 SpeciesIndex = Record[1];
		const uint32 X = AcbkReadU16(Record + 2);
		const uint32 Y = AcbkReadU16(Record + 4);
		const uint32 Scale = AcbkReadU16(Record + 10);
		// Canonical order is (x, y, kit, species), strictly increasing.
		const uint64 Key = static_cast<uint64>(X) << 32 | static_cast<uint64>(Y) << 16 |
			static_cast<uint64>(Kit) << 8 | SpeciesIndex;
		if (Kit >= static_cast<uint32>(Kits.Num()) || SpeciesIndex >= static_cast<uint32>(Species.Num()) ||
			X >= static_cast<uint32>(BlockCm) || Y >= static_cast<uint32>(BlockCm) || Scale == 0 ||
			(Index != 0 && Key <= PreviousKey))
		{
			OutError = TEXT("ACBK placement record is invalid or out of order");
			return false;
		}
		PreviousKey = Key;
	}
	OutBlock.Landblock = Word;
	OutBlock.BaseZcm = Entry.BaseZcm;
	OutBlock.RecordCount = Entry.RecordCount;
	OutBlock.Flags = Entry.Flags;
	OutBlock.SurfaceFrames.Reset();
	OutBlock.SurfaceFrames.Append(Payload, SurfaceFrameBytes);
	OutBlock.Records.Reset();
	OutBlock.Records.Append(Records, Entry.RecordCount * RecordBytes);
	return true;
}

TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>
FAcBiomeFamilyDressingArtifact::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	OutError.Reset();
	if (static_cast<uint64>(Bytes.Num()) > MaximumRawArtifactBytes)
	{
		OutError = TEXT("ACBK is oversized for a resident parse");
		return nullptr;
	}
	const uint8* Data = Bytes.GetData();
	FHeader Header;
	if (!ReadHeader(Data, Bytes.Num(), Header, OutError))
	{
		return nullptr;
	}
	if (Header.FileBytes != static_cast<uint64>(Bytes.Num()) ||
		AcbkHashBytes(Data + Header.PayloadOffset, Header.FileBytes - Header.PayloadOffset) !=
			Header.PayloadDigest)
	{
		OutError = TEXT("ACBK header or payload identity is invalid");
		return nullptr;
	}
	TSharedRef<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>();
	Result->OriginWord = Header.OriginWord;
	Result->RegionSide = Header.Side;
	Result->PayloadOffset = Header.PayloadOffset;
	Result->FileBytes = Header.FileBytes;
	Result->ArtifactIdentity = AcbkHashBytes(Data, Header.FileBytes);
	Result->bArtifactIdentityKnown = true;
	Result->SourceIdentity = Header.SourceDigest;
	Result->SceneryIdentity = Header.SceneryDigest;
	Result->TerrainIdentity = Header.TerrainDigest;
	Result->ClassifierIdentity = Header.ClassifierDigest;
	Result->RecipeIdentity = Header.RecipeDigest;
	if (!Result->ReadTable(Data + HeaderBytes, Header.TableBytes, OutError) ||
		!Result->ReadDirectory(Data + HeaderBytes + Header.TableBytes, Header, OutError))
	{
		return nullptr;
	}
	Result->Blocks.Reserve(Result->Directory.Num());
	for (const TPair<uint32, FDirectoryEntry>& Pair : Result->Directory)
	{
		FAcBiomeFamilyDressingBlock Block;
		if (!Result->VerifyBlockPayload(Pair.Key, Pair.Value,
				Data + Header.PayloadOffset + Pair.Value.PayloadOffset, Block, OutError))
		{
			return nullptr;
		}
		Result->Blocks.Add(Pair.Key, MoveTemp(Block));
	}
	return Result;
}

TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>
FAcBiomeFamilyDressingArtifact::Open(const FString& Path, uint64 ExpectedBytes, FString& OutError)
{
	OutError.Reset();
	// As for ACBC: a loose chunk read through the physical platform file (the pak layer above it
	// has no flags overload and refuses AllowDelete), and AllowDelete lets an ADR 0049 region
	// re-bake replace this chunk in place while the handle keeps reading the bytes its resident
	// directory describes.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformPhysical();
	FFileOpenResult Opened = PlatformFile.OpenRead(*FPaths::ConvertRelativePathToFull(Path),
		IPlatformFile::EOpenReadFlags::AllowWrite | IPlatformFile::EOpenReadFlags::AllowDelete);
	if (Opened.HasError())
	{
		OutError = FString::Printf(TEXT("ACBK file cannot be opened: %s"), *Opened.GetError().GetMessage());
		return nullptr;
	}
	TUniquePtr<IFileHandle> Handle = Opened.StealValue();
	if (!Handle)
	{
		OutError = TEXT("ACBK file cannot be opened");
		return nullptr;
	}
	const int64 Size = Handle->Size();
	if (Size <= 0 || static_cast<uint64>(Size) != ExpectedBytes ||
		static_cast<uint64>(Size) > MaximumFileArtifactBytes)
	{
		OutError = TEXT("ACBK file size does not match its accepted row");
		return nullptr;
	}
	uint8 HeaderData[HeaderBytes];
	if (!Handle->Read(HeaderData, HeaderBytes))
	{
		OutError = TEXT("ACBK header cannot be read");
		return nullptr;
	}
	FHeader Header;
	if (!ReadHeader(HeaderData, HeaderBytes, Header, OutError))
	{
		return nullptr;
	}
	if (Header.FileBytes != static_cast<uint64>(Size))
	{
		OutError = TEXT("ACBK declared length does not match the file");
		return nullptr;
	}
	TArray<uint8> Resident;
	Resident.SetNumUninitialized(
		static_cast<int64>(Header.TableBytes) + static_cast<int64>(Header.BlockCount) * EntryBytes);
	if (!Handle->Read(Resident.GetData(), Resident.Num()))
	{
		OutError = TEXT("ACBK tables cannot be read");
		return nullptr;
	}
	TSharedRef<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>();
	Result->OriginWord = Header.OriginWord;
	Result->RegionSide = Header.Side;
	Result->PayloadOffset = Header.PayloadOffset;
	Result->FileBytes = Header.FileBytes;
	Result->SourceIdentity = Header.SourceDigest;
	Result->SceneryIdentity = Header.SceneryDigest;
	Result->TerrainIdentity = Header.TerrainDigest;
	Result->ClassifierIdentity = Header.ClassifierDigest;
	Result->RecipeIdentity = Header.RecipeDigest;
	if (!Result->ReadTable(Resident.GetData(), Header.TableBytes, OutError) ||
		!Result->ReadDirectory(Resident.GetData() + Header.TableBytes, Header, OutError))
	{
		return nullptr;
	}
	// An Incomplete block is never expanded; verify its (record-free) payload here as Parse does.
	for (const TPair<uint32, FDirectoryEntry>& Pair : Result->Directory)
	{
		if (Pair.Value.Flags != EntryIncomplete)
		{
			continue;
		}
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(Pair.Value.PayloadBytes);
		FAcBiomeFamilyDressingBlock Block;
		if (!Handle->Seek(static_cast<int64>(Header.PayloadOffset + Pair.Value.PayloadOffset)) ||
			!Handle->Read(Payload.GetData(), Payload.Num()) ||
			!Result->VerifyBlockPayload(Pair.Key, Pair.Value, Payload.GetData(), Block, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("ACBK incomplete block payload cannot be read");
			}
			return nullptr;
		}
	}
	Result->File = MoveTemp(Handle);
	return Result;
}

bool FAcBiomeFamilyDressingArtifact::EnsureArtifactIdentity(FString& OutError) const
{
	FScopeLock Lock(&FileLock);
	if (bArtifactIdentityKnown || !File.IsValid())
	{
		return bArtifactIdentityKnown || IsTier();
	}
	if (!AcbkHashFile(*File, FileBytes, ArtifactIdentity))
	{
		OutError = TEXT("ACBK file cannot be hashed");
		return false;
	}
	bArtifactIdentityKnown = true;
	return true;
}

const FAcBiomeDigest& FAcBiomeFamilyDressingArtifact::GetArtifactIdentity() const
{
	FString Error;
	EnsureArtifactIdentity(Error);
	return ArtifactIdentity;
}

bool FAcBiomeFamilyDressingArtifact::ParseChunkFileName(
	const FString& Name, uint32& OutOriginWord, uint32& OutSide)
{
	// acbk_<4 lowercase hex>_<1-3 digits>.acbk, canonical (no leading zeros in the side).
	if (!Name.StartsWith(TEXT("acbk_")) || !Name.EndsWith(TEXT(".acbk")) || Name.Len() < 16 || Name.Len() > 18)
	{
		return false;
	}
	const FString Body = Name.Mid(5, Name.Len() - 10);
	if (Body.Len() < 6 || Body[4] != TEXT('_'))
	{
		return false;
	}
	uint32 Origin = 0;
	for (int32 Index = 0; Index < 4; ++Index)
	{
		const TCHAR Char = Body[Index];
		uint32 Digit;
		if (Char >= TEXT('0') && Char <= TEXT('9')) { Digit = Char - TEXT('0'); }
		else if (Char >= TEXT('a') && Char <= TEXT('f')) { Digit = 10 + Char - TEXT('a'); }
		else { return false; }
		Origin = Origin << 4 | Digit;
	}
	const FString SideText = Body.Mid(5);
	if (SideText.IsEmpty() || SideText.Len() > 3 || SideText[0] == TEXT('0'))
	{
		return false;
	}
	uint32 Side = 0;
	for (int32 Index = 0; Index < SideText.Len(); ++Index)
	{
		if (!FChar::IsDigit(SideText[Index]))
		{
			return false;
		}
		Side = Side * 10 + (SideText[Index] - TEXT('0'));
	}
	if (Origin > 0xFEFE || Side == 0 || Side > WorldSide ||
		(Origin >> 8) + Side > WorldSide || (Origin & 0xFF) + Side > WorldSide)
	{
		return false;
	}
	OutOriginWord = Origin;
	OutSide = Side;
	return true;
}

FString FAcBiomeFamilyDressingArtifact::TierDirectory(const FString& ContentRoot)
{
	return ContentRoot / TEXT("Mattekar") / TEXT("Rendition") / TEXT("BiomeFamilyDressing");
}

TSharedPtr<const FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>
FAcBiomeFamilyDressingArtifact::OpenTier(const FString& Directory, FString& OutError)
{
	OutError.Reset();
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*Directory))
	{
		OutError = TEXT("biome family dressing tier directory is absent");
		return nullptr;
	}
	TArray<FString> Names;
	FileManager.FindFiles(Names, *(Directory / TEXT("*")), /*Files*/ true, /*Directories*/ false);
	TSharedRef<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeFamilyDressingArtifact, ESPMode::ThreadSafe>();
	TSet<uint32> Covered;
	for (const FString& Name : Names)
	{
		if (Name == TEXT("biome_family_dressing_tier_version.txt"))
		{
			continue;
		}
		uint32 Origin = 0;
		uint32 Side = 0;
		if (!ParseChunkFileName(Name, Origin, Side))
		{
			OutError = FString::Printf(TEXT("biome family dressing tier holds a foreign entry: %s"), *Name);
			return nullptr;
		}
		if (Result->TierChunkSide == 0)
		{
			Result->TierChunkSide = Side;
		}
		if (Side != Result->TierChunkSide || (Origin >> 8) % Side != 0 || (Origin & 0xFF) % Side != 0)
		{
			OutError = FString::Printf(TEXT("biome family dressing chunk is off the tier grid: %s"), *Name);
			return nullptr;
		}
		for (uint32 X = 0; X < Side; ++X)
		{
			for (uint32 Y = 0; Y < Side; ++Y)
			{
				const uint32 Word = ((Origin >> 8) + X) << 8 | ((Origin & 0xFF) + Y);
				bool bAlready = false;
				Covered.Add(Word, &bAlready);
				if (bAlready)
				{
					OutError = FString::Printf(TEXT("biome family dressing chunk overlaps another: %s"), *Name);
					return nullptr;
				}
			}
		}
		FChunk Chunk;
		Chunk.Path = Directory / Name;
		Chunk.Bytes = static_cast<uint64>(FMath::Max<int64>(0, FileManager.FileSize(*Chunk.Path)));
		Chunk.OriginWord = Origin;
		Result->Chunks.Add(Origin, MoveTemp(Chunk));
	}
	if (Result->TierChunkSide == 0)
	{
		// Zero chunks: whole-world completeness is a release-gate property; at runtime an
		// uncovered block simply has no family dressing, the fail-closed answer.
		Result->TierChunkSide = WorldSide;
	}
	Result->OriginWord = 0;
	Result->RegionSide = static_cast<uint16>(WorldSide);
	return Result;
}

const FAcBiomeFamilyDressingArtifact* FAcBiomeFamilyDressingArtifact::ResolveChunk(uint32 Landblock) const
{
	if (!IsTier() || Landblock > 0xFEFE)
	{
		return nullptr;
	}
	const uint32 X = Landblock >> 8;
	const uint32 Y = Landblock & 0xFF;
	const uint32 Origin = (X - X % TierChunkSide) << 8 | (Y - Y % TierChunkSide);
	FScopeLock Lock(&ChunkLock);
	FChunk* Chunk = Chunks.Find(Origin);
	if (Chunk == nullptr || Chunk->bFailed)
	{
		return nullptr;
	}
	if (!Chunk->Opened.IsValid())
	{
		FString Error;
		Chunk->Opened = Open(Chunk->Path, Chunk->Bytes, Error);
		if (!Chunk->Opened.IsValid())
		{
			Chunk->bFailed = true;
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome family dressing chunk 0x%04X failed to open: %s (%s)"),
				Origin, *Error, *Chunk->Path);
			return nullptr;
		}
		if (Chunk->Opened->GetOriginWord() != Origin ||
			Chunk->Opened->GetRegionSide() != TierChunkSide)
		{
			Chunk->Opened.Reset();
			Chunk->bFailed = true;
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome family dressing chunk 0x%04X names another region (%s)"),
				Origin, *Chunk->Path);
			return nullptr;
		}
	}
	return Chunk->Opened.Get();
}

const TArray<FAcBiomeFamilyDressingKit>* FAcBiomeFamilyDressingArtifact::FindKits(uint32 Landblock) const
{
	if (!IsTier())
	{
		return &Kits;
	}
	const FAcBiomeFamilyDressingArtifact* Chunk = ResolveChunk(Landblock);
	return Chunk ? &Chunk->Kits : nullptr;
}

uint32 FAcBiomeFamilyDressingArtifact::GetOpenedChunkCount() const
{
	FScopeLock Lock(&ChunkLock);
	uint32 Count = 0;
	for (const TPair<uint32, FChunk>& Pair : Chunks)
	{
		Count += Pair.Value.Opened.IsValid() ? 1u : 0u;
	}
	return Count;
}

bool FAcBiomeFamilyDressingArtifact::LoadBlockFromFile(
	uint32 Word, const FDirectoryEntry& Entry, FAcBiomeFamilyDressingBlock& OutBlock,
	FString& OutError) const
{
	TArray<uint8> Payload;
	Payload.SetNumUninitialized(Entry.PayloadBytes);
	{
		FScopeLock Lock(&FileLock);
		if (!File.IsValid() ||
			!File->Seek(static_cast<int64>(PayloadOffset + Entry.PayloadOffset)) ||
			!File->Read(Payload.GetData(), Payload.Num()))
		{
			OutError = TEXT("ACBK block payload cannot be read");
			return false;
		}
	}
	return VerifyBlockPayload(Word, Entry, Payload.GetData(), OutBlock, OutError);
}

bool FAcBiomeFamilyDressingArtifact::HasBlock(uint32 Landblock) const
{
	if (IsTier())
	{
		const FAcBiomeFamilyDressingArtifact* Chunk = ResolveChunk(Landblock);
		return Chunk != nullptr && Chunk->HasBlock(Landblock);
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	return Entry != nullptr && Entry->Flags == EntryComplete;
}

uint32 FAcBiomeFamilyDressingArtifact::GetBlockFlags(uint32 Landblock) const
{
	if (IsTier())
	{
		const FAcBiomeFamilyDressingArtifact* Chunk = ResolveChunk(Landblock);
		return Chunk != nullptr ? Chunk->GetBlockFlags(Landblock) : 0u;
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	return Entry != nullptr ? Entry->Flags : 0u;
}

const FAcBiomeFamilyDressingBlock* FAcBiomeFamilyDressingArtifact::FindBlock(uint32 Landblock) const
{
	return Blocks.Find(Landblock);
}

bool FAcBiomeFamilyDressingArtifact::ExpandBlock(uint32 Landblock,
	TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const
{
	OutError.Reset();
	OutPlacements.Reset();
	if (IsTier())
	{
		const FAcBiomeFamilyDressingArtifact* Chunk = ResolveChunk(Landblock);
		if (Chunk == nullptr)
		{
			OutError = TEXT("ACBK landblock has no chunk");
			return false;
		}
		return Chunk->ExpandBlock(Landblock, OutPlacements, OutError);
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	if (Entry == nullptr)
	{
		OutError = TEXT("ACBK landblock is absent");
		return false;
	}
	if (Entry->Flags != EntryComplete)
	{
		OutError = TEXT("ACBK landblock is incomplete");
		return false;
	}
	if (const FAcBiomeFamilyDressingBlock* Resident = Blocks.Find(Landblock))
	{
		return ExpandLoadedBlock(Landblock, *Resident, OutPlacements, OutError);
	}
	if (!EnsureArtifactIdentity(OutError))
	{
		return false;
	}
	FAcBiomeFamilyDressingBlock Loaded;
	if (!LoadBlockFromFile(Landblock, *Entry, Loaded, OutError))
	{
		return false;
	}
	return ExpandLoadedBlock(Landblock, Loaded, OutPlacements, OutError);
}

bool FAcBiomeFamilyDressingArtifact::ExpandLoadedBlock(uint32 Landblock,
	const FAcBiomeFamilyDressingBlock& Block,
	TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const
{
	OutPlacements.Reserve(Block.RecordCount);
	uint8 WordBytes[4]{
		static_cast<uint8>(Landblock), static_cast<uint8>(Landblock >> 8),
		static_cast<uint8>(Landblock >> 16), static_cast<uint8>(Landblock >> 24),
	};
	// One zone per family present in the block: the response groups partition by it.
	TMap<int32, FAcBiomeDigest> ZoneByKit;
	for (uint32 Index = 0; Index < Block.RecordCount; ++Index)
	{
		const uint8* Record = Block.Records.GetData() + static_cast<uint64>(Index) * RecordBytes;
		const int32 KitIndex = Record[0];
		const FAcBiomeFamilyDressingKit& Kit = Kits[KitIndex];
		const FAcBiomeFamilyDressingSpecies& Row = Species[Record[1]];
		FAcBiomeDigest* Zone = ZoneByKit.Find(KitIndex);
		if (Zone == nullptr)
		{
			const auto Family = StringCast<ANSICHAR>(*Kit.Family);
			Zone = &ZoneByKit.Add(KitIndex, AcbkDomainHash("MattekarBiomeFamilyZoneV1", {
				AcbkDigestView(ArtifactIdentity), MakeArrayView(WordBytes, 4),
				MakeArrayView(reinterpret_cast<const uint8*>(Family.Get()), Family.Length()),
			}));
		}
		uint8 IndexBytes[4]{
			static_cast<uint8>(Index), static_cast<uint8>(Index >> 8),
			static_cast<uint8>(Index >> 16), static_cast<uint8>(Index >> 24),
		};
		FAcBiomeDressingPlacement& Placement = OutPlacements.AddDefaulted_GetRef();
		Placement.ZoneId = *Zone;
		Placement.PlacementKey = AcbkDomainHash("MattekarBiomeFamilyPlacementV1", {
			AcbkDigestView(ArtifactIdentity), MakeArrayView(WordBytes, 4), MakeArrayView(IndexBytes, 4),
		});
		Placement.QualityRank = AcbkDomainHash("MattekarBiomeFamilyQualityV1", {
			AcbkDigestView(Placement.PlacementKey),
		});
		Placement.ProfileKey = Kit.Family;
		Placement.FamilyKitIndex = KitIndex;
		Placement.SpeciesKey = Row.Key;
		Placement.Landblock = Landblock;
		Placement.Layer = Row.Layer;
		Placement.LocalXcm = AcbkReadU16(Record + 2);
		Placement.LocalYcm = AcbkReadU16(Record + 4);
		Placement.LocalZcm = Block.BaseZcm + static_cast<int32>(AcbkReadU16(Record + 6));
		Placement.YawTurnI16 = static_cast<int16>(AcbkReadU16(Record + 8));
		Placement.ScaleQ16_16 = static_cast<uint32>(AcbkReadU16(Record + 10)) * (65536u / ScaleUnit);
		Placement.CandidateCellX = Placement.LocalXcm / TerrainCellCm;
		Placement.CandidateCellY = Placement.LocalYcm / TerrainCellCm;
		if (Row.Alignment == AlignSurface)
		{
			// The baked frame of the terrain triangle under the record, as ACBC selects it.
			const uint32 Cell = Placement.CandidateCellY * 8 + Placement.CandidateCellX;
			const int32 CellXcm = Placement.LocalXcm % TerrainCellCm;
			const int32 CellYcm = Placement.LocalYcm % TerrainCellCm;
			const bool bSplit = (Block.SurfaceFrames[Cell >> 3] & (1u << (Cell & 7))) != 0;
			const bool bFirstTriangle = bSplit ? CellXcm + CellYcm <= TerrainCellCm : CellYcm <= CellXcm;
			const uint32 FrameOffset = SurfaceSplitBytes + (Cell * 2 + (bFirstTriangle ? 0 : 1)) * 4;
			Placement.PitchTurnI16 = static_cast<int16>(AcbkReadU16(Block.SurfaceFrames.GetData() + FrameOffset));
			Placement.RollTurnI16 = static_cast<int16>(AcbkReadU16(Block.SurfaceFrames.GetData() + FrameOffset + 2));
		}
		Placement.ResponseClass = Row.ResponseClass;
		Placement.Flags = Row.Flags;
		Placement.Variation01 = static_cast<float>(Placement.PlacementKey.Bytes[0]) / 255.0f;
	}
	return true;
}
