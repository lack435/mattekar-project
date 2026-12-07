#include "AcBiomeCompactCoverageArtifact.h"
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
	constexpr uint32 AcbcMagic =
		static_cast<uint32>('A') | (static_cast<uint32>('C') << 8) |
		(static_cast<uint32>('B') << 16) | (static_cast<uint32>('C') << 24);
	constexpr uint32 AcbcVersion = 3;
	constexpr uint32 AcbcHeaderBytes = 176;
	constexpr uint32 AcbcEntryBytes = 64;
	constexpr uint8 AcbcAcceptedSourceIdentity[32] = {
		0x20, 0xE1, 0xB1, 0x4B, 0x74, 0x9D, 0xEC, 0x23,
		0xC1, 0x47, 0xBF, 0x95, 0x81, 0x53, 0x53, 0xF9,
		0x63, 0x8C, 0x20, 0x77, 0x8D, 0x30, 0xDA, 0x08,
		0xDD, 0x32, 0xED, 0xB1, 0xD9, 0x08, 0xDB, 0x20,
	};

	uint16 AcbcReadU16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) | static_cast<uint16>(Data[1]) << 8;
	}

	uint32 AcbcReadU32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) | static_cast<uint32>(Data[1]) << 8 |
			static_cast<uint32>(Data[2]) << 16 | static_cast<uint32>(Data[3]) << 24;
	}

	int32 AcbcReadI32(const uint8* Data) { return static_cast<int32>(AcbcReadU32(Data)); }

	uint64 AcbcReadU64(const uint8* Data)
	{
		return static_cast<uint64>(AcbcReadU32(Data)) |
			static_cast<uint64>(AcbcReadU32(Data + 4)) << 32;
	}

	FAcBiomeDigest AcbcReadDigest(const uint8* Data)
	{
		FAcBiomeDigest Result;
		FMemory::Memcpy(Result.Bytes.GetData(), Data, Result.Bytes.Num());
		return Result;
	}

	FAcBiomeDigest AcbcHashBytes(const uint8* Data, uint64 Bytes)
	{
		FAcBiomeDigest Result;
		if (Bytes <= static_cast<uint64>(MAX_int32))
		{
			SHA256(Data, static_cast<size_t>(Bytes), Result.Bytes.GetData());
		}
		return Result;
	}

	void AcbcHashU32(SHA256_CTX& Context, uint32 Value)
	{
		const uint8 Bytes[4]{
			static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24),
		};
		SHA256_Update(&Context, Bytes, sizeof(Bytes));
	}

	FAcBiomeDigest AcbcDomainHash(const ANSICHAR* Domain,
		std::initializer_list<TConstArrayView<uint8>> Parts)
	{
		SHA256_CTX Context;
		FAcBiomeDigest Result;
		SHA256_Init(&Context);
		SHA256_Update(&Context, Domain, FCStringAnsi::Strlen(Domain) + 1);
		for (const TConstArrayView<uint8> Part : Parts)
		{
			AcbcHashU32(Context, static_cast<uint32>(Part.Num()));
			if (!Part.IsEmpty()) { SHA256_Update(&Context, Part.GetData(), Part.Num()); }
		}
		SHA256_Final(Result.Bytes.GetData(), &Context);
		return Result;
	}

	TConstArrayView<uint8> AcbcDigestView(const FAcBiomeDigest& Digest)
	{
		return MakeArrayView(Digest.Bytes.GetData(), Digest.Bytes.Num());
	}

	FAcBiomeDigest AcbcCandidateSeed(uint32 Word, uint16 X, uint16 Y)
	{
		uint8 Candidate[8]{
			static_cast<uint8>(Word), static_cast<uint8>(Word >> 8),
			static_cast<uint8>(Word >> 16), static_cast<uint8>(Word >> 24),
			static_cast<uint8>(X), static_cast<uint8>(X >> 8),
			static_cast<uint8>(Y), static_cast<uint8>(Y >> 8),
		};
		return AcbcDomainHash("MattekarTemperateCoverageCandidateV1", {
			MakeArrayView(AcbcAcceptedSourceIdentity, 32), MakeArrayView(Candidate, 8),
		});
	}

	int16 AcbcCandidateYaw(const FAcBiomeDigest& Seed)
	{
		const uint16 Raw = AcbcReadU16(Seed.Bytes.GetData() + 9);
		int32 Result = FMath::RoundHalfFromZero(
			(static_cast<double>(Raw) / 65536.0 - 0.5) * 32768.0);
		return static_cast<int16>(Result == 16384 ? -16384 : Result);
	}

	bool AcbcRangeFits(uint64 Offset, uint64 Count, uint64 Total)
	{
		return Offset <= Total && Count <= Total - Offset;
	}

	/** Streaming SHA-256 of a whole file; the fallback when no accepted-set digest is supplied. */
	bool AcbcHashFile(IFileHandle& File, uint64 FileBytes, FAcBiomeDigest& OutDigest)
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
}

FAcBiomeCompactCoverageArtifact::~FAcBiomeCompactCoverageArtifact() = default;

bool FAcBiomeCompactCoverageArtifact::ReadHeader(
	const uint8* Data, uint64 AvailableBytes, FHeader& OutHeader, FString& OutError)
{
	if (AvailableBytes < AcbcHeaderBytes)
	{
		OutError = TEXT("ACBC is truncated");
		return false;
	}
	const uint32 Magic = AcbcReadU32(Data);
	const uint32 Version = AcbcReadU32(Data + 4);
	const uint32 DeclaredHeaderBytes = AcbcReadU32(Data + 8);
	OutHeader.FileBytes = AcbcReadU64(Data + 12);
	OutHeader.OriginWord = AcbcReadU32(Data + 20);
	OutHeader.Side = AcbcReadU16(Data + 24);
	const uint16 Grid = AcbcReadU16(Data + 26);
	OutHeader.BlockCount = AcbcReadU32(Data + 28);
	const uint32 Recipe = AcbcReadU32(Data + 32);
	const uint32 DeclaredEntryBytes = AcbcReadU32(Data + 36);
	OutHeader.PayloadOffset = AcbcReadU64(Data + 40);
	OutHeader.SourceDigest = AcbcReadDigest(Data + 48);
	OutHeader.SceneryDigest = AcbcReadDigest(Data + 80);
	OutHeader.TerrainDigest = AcbcReadDigest(Data + 112);
	OutHeader.PayloadDigest = AcbcReadDigest(Data + 144);
	const uint32 OriginX = OutHeader.OriginWord >> 8;
	const uint32 OriginY = OutHeader.OriginWord & 0xFF;
	if (Magic != AcbcMagic || Version != AcbcVersion ||
		DeclaredHeaderBytes != AcbcHeaderBytes ||
		OutHeader.Side == 0 || OutHeader.Side > WorldSide ||
		OutHeader.OriginWord > 0xFEFE ||
		OriginX + OutHeader.Side > WorldSide || OriginY + OutHeader.Side > WorldSide ||
		Grid != GridSide ||
		OutHeader.BlockCount != static_cast<uint32>(OutHeader.Side) * OutHeader.Side ||
		Recipe != RecipeRevision || DeclaredEntryBytes != AcbcEntryBytes ||
		OutHeader.SourceDigest == FAcBiomeDigest{} || OutHeader.SceneryDigest == FAcBiomeDigest{} ||
		OutHeader.TerrainDigest == FAcBiomeDigest{} ||
		OutHeader.PayloadOffset !=
			AcbcHeaderBytes + static_cast<uint64>(OutHeader.BlockCount) * AcbcEntryBytes ||
		OutHeader.PayloadOffset > OutHeader.FileBytes)
	{
		OutError = TEXT("ACBC header is invalid");
		return false;
	}
	return true;
}

bool FAcBiomeCompactCoverageArtifact::ReadDirectory(
	const uint8* DirectoryData, const FHeader& Header, FString& OutError)
{
	const uint64 PayloadBytes = Header.FileBytes - Header.PayloadOffset;
	uint32 PreviousWord = 0;
	uint64 ExpectedMaskOffset = 0;
	Directory.Reserve(Header.BlockCount);
	for (uint32 Index = 0; Index < Header.BlockCount; ++Index)
	{
		const uint8* Row = DirectoryData + static_cast<uint64>(Index) * AcbcEntryBytes;
		const uint32 Word = AcbcReadU32(Row);
		FDirectoryEntry Entry;
		Entry.BaseZcm = AcbcReadI32(Row + 4);
		Entry.AcceptedCount = AcbcReadU32(Row + 8);
		Entry.MaskOffset = AcbcReadU32(Row + 12);
		const uint32 HeightOffset = AcbcReadU32(Row + 16);
		Entry.HeightBytes = AcbcReadU32(Row + 20);
		Entry.Digest = AcbcReadDigest(Row + 24);
		Entry.Flags = AcbcReadU32(Row + 56);
		const uint32 Reserved = AcbcReadU32(Row + 60);
		const uint32 WordX = Word >> 8;
		const uint32 WordY = Word & 0xFF;
		if ((Index != 0 && Word <= PreviousWord) || Word > 0xFEFE ||
			WordX < (Header.OriginWord >> 8) || WordX >= (Header.OriginWord >> 8) + Header.Side ||
			WordY < (Header.OriginWord & 0xFF) || WordY >= (Header.OriginWord & 0xFF) + Header.Side ||
			Entry.MaskOffset != ExpectedMaskOffset ||
			(Entry.Flags != EntryComplete && Entry.Flags != EntryIncomplete) || Reserved ||
			(Entry.Flags == EntryIncomplete && Entry.AcceptedCount != 0) ||
			HeightOffset != static_cast<uint64>(Entry.MaskOffset) + MaskBytes + SurfaceFrameBytes ||
			Entry.AcceptedCount > GridSide * GridSide ||
			Entry.HeightBytes != Entry.AcceptedCount * 2u ||
			!AcbcRangeFits(Entry.MaskOffset, MaskBytes + SurfaceFrameBytes + Entry.HeightBytes, PayloadBytes))
		{
			OutError = TEXT("ACBC block directory is noncanonical");
			return false;
		}
		PreviousWord = Word;
		ExpectedMaskOffset = static_cast<uint64>(HeightOffset) + Entry.HeightBytes;
		PlacementCount += Entry.AcceptedCount;
		if (Entry.Flags == EntryComplete)
		{
			++CompleteBlockCount;
		}
		Directory.Add(Word, Entry);
	}
	if (ExpectedMaskOffset != PayloadBytes)
	{
		OutError = TEXT("ACBC payload has trailing bytes");
		return false;
	}
	return true;
}

bool FAcBiomeCompactCoverageArtifact::VerifyBlockPayload(
	uint32 Word, const FDirectoryEntry& Entry, const uint8* Payload,
	FAcBiomeCompactCoverageBlock& OutBlock, FString& OutError)
{
	uint32 MaskCount = 0;
	for (uint32 Byte = 0; Byte < MaskBytes; ++Byte)
	{
		MaskCount += FMath::CountBits(Payload[Byte]);
	}
	if (MaskCount != Entry.AcceptedCount)
	{
		OutError = TEXT("ACBC admission mask count is invalid");
		return false;
	}
	uint8 Prefix[12];
	FMemory::Memcpy(Prefix, &Word, 4);
	FMemory::Memcpy(Prefix + 4, &Entry.BaseZcm, 4);
	FMemory::Memcpy(Prefix + 8, &Entry.AcceptedCount, 4);
	SHA256_CTX Context;
	FAcBiomeDigest Digest;
	SHA256_Init(&Context);
	SHA256_Update(&Context, Prefix, sizeof(Prefix));
	SHA256_Update(&Context, Payload, MaskBytes + SurfaceFrameBytes + Entry.HeightBytes);
	SHA256_Final(Digest.Bytes.GetData(), &Context);
	if (Digest != Entry.Digest)
	{
		OutError = TEXT("ACBC block digest is invalid");
		return false;
	}
	OutBlock.Landblock = Word;
	OutBlock.BaseZcm = Entry.BaseZcm;
	OutBlock.AcceptedCount = Entry.AcceptedCount;
	OutBlock.Flags = Entry.Flags;
	OutBlock.AdmissionMask.Reset();
	OutBlock.AdmissionMask.Append(Payload, MaskBytes);
	OutBlock.SurfaceFrames.Reset();
	OutBlock.SurfaceFrames.Append(Payload + MaskBytes, SurfaceFrameBytes);
	OutBlock.HeightDeltasCm.Reset(Entry.AcceptedCount);
	const uint8* HeightData = Payload + MaskBytes + SurfaceFrameBytes;
	for (uint32 Height = 0; Height < Entry.AcceptedCount; ++Height)
	{
		OutBlock.HeightDeltasCm.Add(AcbcReadU16(HeightData + Height * 2));
	}
	return true;
}

TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>
FAcBiomeCompactCoverageArtifact::Parse(TConstArrayView<uint8> Bytes, FString& OutError)
{
	OutError.Reset();
	if (static_cast<uint64>(Bytes.Num()) > MaximumRawArtifactBytes)
	{
		OutError = TEXT("ACBC is oversized for a resident parse");
		return nullptr;
	}
	const uint8* Data = Bytes.GetData();
	FHeader Header;
	if (!ReadHeader(Data, Bytes.Num(), Header, OutError))
	{
		return nullptr;
	}
	if (Header.FileBytes != static_cast<uint64>(Bytes.Num()) ||
		AcbcHashBytes(Data + Header.PayloadOffset, Header.FileBytes - Header.PayloadOffset) !=
			Header.PayloadDigest)
	{
		OutError = TEXT("ACBC header or payload identity is invalid");
		return nullptr;
	}

	TSharedRef<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>();
	Result->OriginWord = Header.OriginWord;
	Result->RegionSide = Header.Side;
	Result->PayloadOffset = Header.PayloadOffset;
	Result->FileBytes = Header.FileBytes;
	Result->ArtifactIdentity = AcbcHashBytes(Data, Header.FileBytes);
	Result->bArtifactIdentityKnown = true;
	Result->SourceIdentity = Header.SourceDigest;
	Result->SceneryIdentity = Header.SceneryDigest;
	Result->TerrainIdentity = Header.TerrainDigest;
	if (!Result->ReadDirectory(Data + AcbcHeaderBytes, Header, OutError))
	{
		return nullptr;
	}
	Result->Blocks.Reserve(Result->Directory.Num());
	for (const TPair<uint32, FDirectoryEntry>& Pair : Result->Directory)
	{
		FAcBiomeCompactCoverageBlock Block;
		if (!VerifyBlockPayload(Pair.Key, Pair.Value,
				Data + Header.PayloadOffset + Pair.Value.MaskOffset, Block, OutError))
		{
			return nullptr;
		}
		if (Pair.Value.Flags == EntryIncomplete &&
			Block.AdmissionMask.ContainsByPredicate([](uint8 Byte) { return Byte != 0; }))
		{
			OutError = TEXT("ACBC incomplete block admits candidates");
			return nullptr;
		}
		Result->Blocks.Add(Pair.Key, MoveTemp(Block));
	}
	return Result;
}

TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>
FAcBiomeCompactCoverageArtifact::Open(
	const FString& Path, uint64 ExpectedBytes, FString& OutError)
{
	OutError.Reset();
	// Tier chunks are loose files, never in a pak. Read them through the physical platform file:
	// a packaged game's top layer is the pak platform file, which has no flags overload, and the
	// base IPlatformFile refuses AllowDelete outright -- every chunk failed to open there.
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformPhysical();
	// AllowWrite: a Local set re-staged beside a running editor does not hit a sharing
	// violation. AllowDelete: an ADR 0049 region re-bake replaces a tier chunk in place while
	// this handle keeps reading the bytes its resident directory describes.
	FFileOpenResult Opened = PlatformFile.OpenRead(*FPaths::ConvertRelativePathToFull(Path),
		IPlatformFile::EOpenReadFlags::AllowWrite | IPlatformFile::EOpenReadFlags::AllowDelete);
	if (Opened.HasError())
	{
		OutError = FString::Printf(TEXT("ACBC file cannot be opened: %s"), *Opened.GetError().GetMessage());
		return nullptr;
	}
	TUniquePtr<IFileHandle> Handle = Opened.StealValue();
	if (!Handle)
	{
		OutError = TEXT("ACBC file cannot be opened");
		return nullptr;
	}
	const int64 Size = Handle->Size();
	if (Size <= 0 || static_cast<uint64>(Size) != ExpectedBytes ||
		static_cast<uint64>(Size) > MaximumFileArtifactBytes)
	{
		OutError = TEXT("ACBC file size does not match its accepted row");
		return nullptr;
	}
	uint8 HeaderBytes[AcbcHeaderBytes];
	if (!Handle->Read(HeaderBytes, AcbcHeaderBytes))
	{
		OutError = TEXT("ACBC header cannot be read");
		return nullptr;
	}
	FHeader Header;
	if (!ReadHeader(HeaderBytes, AcbcHeaderBytes, Header, OutError))
	{
		return nullptr;
	}
	if (Header.FileBytes != static_cast<uint64>(Size))
	{
		OutError = TEXT("ACBC declared length does not match the file");
		return nullptr;
	}
	TArray<uint8> DirectoryBytes;
	DirectoryBytes.SetNumUninitialized(static_cast<int64>(Header.BlockCount) * AcbcEntryBytes);
	if (!Handle->Read(DirectoryBytes.GetData(), DirectoryBytes.Num()))
	{
		OutError = TEXT("ACBC directory cannot be read");
		return nullptr;
	}
	TSharedRef<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>();
	Result->OriginWord = Header.OriginWord;
	Result->RegionSide = Header.Side;
	Result->PayloadOffset = Header.PayloadOffset;
	Result->FileBytes = Header.FileBytes;
	Result->SourceIdentity = Header.SourceDigest;
	Result->SceneryIdentity = Header.SceneryDigest;
	Result->TerrainIdentity = Header.TerrainDigest;
	if (!Result->ReadDirectory(DirectoryBytes.GetData(), Header, OutError))
	{
		return nullptr;
	}
	// An Incomplete block is never expanded, so its payload would otherwise go unchecked.
	// Verify it here as Parse() does: the digest must hold and the mask must admit nothing.
	// Such blocks are rare (a failed footprint target), so this stays cheap on a world file.
	for (const TPair<uint32, FDirectoryEntry>& Pair : Result->Directory)
	{
		if (Pair.Value.Flags != EntryIncomplete)
		{
			continue;
		}
		TArray<uint8> Payload;
		Payload.SetNumUninitialized(MaskBytes + SurfaceFrameBytes + Pair.Value.HeightBytes);
		FAcBiomeCompactCoverageBlock Block;
		if (!Handle->Seek(static_cast<int64>(Header.PayloadOffset + Pair.Value.MaskOffset)) ||
			!Handle->Read(Payload.GetData(), Payload.Num()) ||
			!VerifyBlockPayload(Pair.Key, Pair.Value, Payload.GetData(), Block, OutError))
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("ACBC incomplete block payload cannot be read");
			}
			return nullptr;
		}
		if (Block.AdmissionMask.ContainsByPredicate([](uint8 Byte) { return Byte != 0; }))
		{
			OutError = TEXT("ACBC incomplete block admits candidates");
			return nullptr;
		}
	}
	// Placement identity binds the whole-file digest, so Open() mode must derive the same
	// value Parse() does. The streaming pass is deferred to the first expansion
	// (EnsureArtifactIdentity) so that opening a chunk to answer HasBlock() stays a
	// directory read, not a hash of the whole file.
	Result->File = MoveTemp(Handle);
	return Result;
}

bool FAcBiomeCompactCoverageArtifact::EnsureArtifactIdentity(FString& OutError) const
{
	FScopeLock Lock(&FileLock);
	if (bArtifactIdentityKnown || !File.IsValid())
	{
		// Resident artifacts hashed at Parse(); a tier set has no identity of its own.
		return bArtifactIdentityKnown || IsTier();
	}
	if (!AcbcHashFile(*File, FileBytes, ArtifactIdentity))
	{
		OutError = TEXT("ACBC file cannot be hashed");
		return false;
	}
	bArtifactIdentityKnown = true;
	return true;
}

const FAcBiomeDigest& FAcBiomeCompactCoverageArtifact::GetArtifactIdentity() const
{
	FString Error;
	EnsureArtifactIdentity(Error);
	return ArtifactIdentity;
}

bool FAcBiomeCompactCoverageArtifact::ParseChunkFileName(
	const FString& Name, uint32& OutOriginWord, uint32& OutSide)
{
	// acbc_<4 lowercase hex>_<1-3 digits>.acbc, canonical (no leading zeros in the side).
	if (!Name.StartsWith(TEXT("acbc_")) || !Name.EndsWith(TEXT(".acbc")) || Name.Len() < 16 || Name.Len() > 18)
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

FString FAcBiomeCompactCoverageArtifact::TierDirectory(const FString& ContentRoot)
{
	return ContentRoot / TEXT("Mattekar") / TEXT("Rendition") / TEXT("BiomeCoverage");
}

TSharedPtr<const FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>
FAcBiomeCompactCoverageArtifact::OpenTier(const FString& Directory, FString& OutError)
{
	OutError.Reset();
	IFileManager& FileManager = IFileManager::Get();
	if (!FileManager.DirectoryExists(*Directory))
	{
		OutError = TEXT("biome coverage tier directory is absent");
		return nullptr;
	}
	TArray<FString> Names;
	FileManager.FindFiles(Names, *(Directory / TEXT("*")), /*Files*/ true, /*Directories*/ false);
	TSharedRef<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe> Result =
		MakeShared<FAcBiomeCompactCoverageArtifact, ESPMode::ThreadSafe>();
	TSet<uint32> Covered;
	for (const FString& Name : Names)
	{
		if (Name == TEXT("biome_coverage_tier_version.txt"))
		{
			continue;
		}
		uint32 Origin = 0;
		uint32 Side = 0;
		if (!ParseChunkFileName(Name, Origin, Side))
		{
			OutError = FString::Printf(TEXT("biome coverage tier holds a foreign entry: %s"), *Name);
			return nullptr;
		}
		if (Result->TierChunkSide == 0)
		{
			Result->TierChunkSide = Side;
		}
		if (Side != Result->TierChunkSide || (Origin >> 8) % Side != 0 || (Origin & 0xFF) % Side != 0)
		{
			OutError = FString::Printf(TEXT("biome coverage chunk is off the tier grid: %s"), *Name);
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
					OutError = FString::Printf(TEXT("biome coverage chunk overlaps another: %s"), *Name);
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
		// No chunks at all: a set that covers no block. Whole-world completeness is a
		// release-gate property (biome_coverage_tier_v1 refuses to bind or stage a partial
		// tier); at runtime an uncovered block simply has no compact coverage, which is the
		// fail-closed answer, so the set is not rejected here.
		Result->TierChunkSide = WorldSide;
	}
	Result->OriginWord = 0;
	Result->RegionSide = static_cast<uint16>(WorldSide);
	return Result;
}

const FAcBiomeCompactCoverageArtifact* FAcBiomeCompactCoverageArtifact::ResolveChunk(
	uint32 Landblock) const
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
			// Fail closed for this chunk only, once: its blocks read as absent from here on.
			Chunk->bFailed = true;
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome coverage chunk 0x%04X failed to open: %s (%s)"),
				Origin, *Error, *Chunk->Path);
			return nullptr;
		}
		if (Chunk->Opened->GetOriginWord() != Origin ||
			Chunk->Opened->GetRegionSide() != TierChunkSide)
		{
			Chunk->Opened.Reset();
			Chunk->bFailed = true;
			UE_LOG(LogAcWorldStream, Warning, TEXT("biome coverage chunk 0x%04X names another region (%s)"),
				Origin, *Chunk->Path);
			return nullptr;
		}
	}
	return Chunk->Opened.Get();
}

uint32 FAcBiomeCompactCoverageArtifact::GetOpenedChunkCount() const
{
	FScopeLock Lock(&ChunkLock);
	uint32 Count = 0;
	for (const TPair<uint32, FChunk>& Pair : Chunks)
	{
		Count += Pair.Value.Opened.IsValid() ? 1u : 0u;
	}
	return Count;
}

bool FAcBiomeCompactCoverageArtifact::LoadBlockFromFile(
	uint32 Word, const FDirectoryEntry& Entry, FAcBiomeCompactCoverageBlock& OutBlock,
	FString& OutError) const
{
	const uint32 Bytes = MaskBytes + SurfaceFrameBytes + Entry.HeightBytes;
	TArray<uint8> Payload;
	Payload.SetNumUninitialized(Bytes);
	{
		FScopeLock Lock(&FileLock);
		if (!File.IsValid() ||
			!File->Seek(static_cast<int64>(PayloadOffset + Entry.MaskOffset)) ||
			!File->Read(Payload.GetData(), Bytes))
		{
			OutError = TEXT("ACBC block payload cannot be read");
			return false;
		}
	}
	return VerifyBlockPayload(Word, Entry, Payload.GetData(), OutBlock, OutError);
}

bool FAcBiomeCompactCoverageArtifact::ReplacesSparseSpecies(const FString& SpeciesKey)
{
	return SpeciesKey == TEXT("species/short-grass") ||
		SpeciesKey == TEXT("species/grass-blade") ||
		SpeciesKey == TEXT("species/grass-blade-b");
}

bool FAcBiomeCompactCoverageArtifact::HasBlock(uint32 Landblock) const
{
	if (IsTier())
	{
		const FAcBiomeCompactCoverageArtifact* Chunk = ResolveChunk(Landblock);
		return Chunk != nullptr && Chunk->HasBlock(Landblock);
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	return Entry != nullptr && Entry->Flags == EntryComplete;
}

uint32 FAcBiomeCompactCoverageArtifact::GetBlockFlags(uint32 Landblock) const
{
	if (IsTier())
	{
		const FAcBiomeCompactCoverageArtifact* Chunk = ResolveChunk(Landblock);
		return Chunk != nullptr ? Chunk->GetBlockFlags(Landblock) : 0u;
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	return Entry != nullptr ? Entry->Flags : 0u;
}

const FAcBiomeCompactCoverageBlock* FAcBiomeCompactCoverageArtifact::FindBlock(
	uint32 Landblock) const
{
	return Blocks.Find(Landblock);
}

bool FAcBiomeCompactCoverageArtifact::ExpandBlock(uint32 Landblock,
	TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const
{
	OutError.Reset();
	OutPlacements.Reset();
	if (IsTier())
	{
		const FAcBiomeCompactCoverageArtifact* Chunk = ResolveChunk(Landblock);
		if (Chunk == nullptr)
		{
			OutError = TEXT("ACBC landblock has no chunk");
			return false;
		}
		return Chunk->ExpandBlock(Landblock, OutPlacements, OutError);
	}
	const FDirectoryEntry* Entry = Directory.Find(Landblock);
	if (Entry == nullptr)
	{
		OutError = TEXT("ACBC landblock is absent");
		return false;
	}
	if (Entry->Flags != EntryComplete)
	{
		OutError = TEXT("ACBC landblock is incomplete");
		return false;
	}
	if (const FAcBiomeCompactCoverageBlock* Resident = Blocks.Find(Landblock))
	{
		return ExpandLoadedBlock(Landblock, *Resident, OutPlacements, OutError);
	}
	if (!EnsureArtifactIdentity(OutError))
	{
		return false;
	}
	FAcBiomeCompactCoverageBlock Loaded;
	if (!LoadBlockFromFile(Landblock, *Entry, Loaded, OutError))
	{
		return false;
	}
	return ExpandLoadedBlock(Landblock, Loaded, OutPlacements, OutError);
}

bool FAcBiomeCompactCoverageArtifact::ExpandLoadedBlock(uint32 Landblock,
	const FAcBiomeCompactCoverageBlock& Block,
	TArray<FAcBiomeDressingPlacement>& OutPlacements, FString& OutError) const
{
	OutPlacements.Reserve(Block.AcceptedCount);
	uint32 HeightIndex = 0;
	const uint32 SubcellsPerParent = GridSide / 8;
	uint8 WordBytes[4]{
		static_cast<uint8>(Landblock), static_cast<uint8>(Landblock >> 8),
		static_cast<uint8>(Landblock >> 16), static_cast<uint8>(Landblock >> 24),
	};
	const FAcBiomeDigest Zone = AcbcDomainHash("MattekarBiomeCompactZoneV1", {
		AcbcDigestView(ArtifactIdentity), MakeArrayView(WordBytes, 4),
	});
	for (uint32 Candidate = 0; Candidate < GridSide * GridSide; ++Candidate)
	{
		if ((Block.AdmissionMask[Candidate >> 3] & (1u << (Candidate & 7))) == 0)
		{
			continue;
		}
		if (HeightIndex >= static_cast<uint32>(Block.HeightDeltasCm.Num()))
		{
			OutError = TEXT("ACBC height stream ended early");
			OutPlacements.Reset();
			return false;
		}
		const uint16 FineX = Candidate % GridSide;
		const uint16 FineY = Candidate / GridSide;
		const FAcBiomeDigest Seed = AcbcCandidateSeed(Landblock, FineX, FineY);
		const int32 JitterSpan = JitterMaximumCm * 2 + 1;
		const int32 JitterX = static_cast<int32>(AcbcReadU16(Seed.Bytes.GetData())) *
			JitterSpan / 65536 - JitterMaximumCm;
		const int32 JitterY = static_cast<int32>(AcbcReadU16(Seed.Bytes.GetData() + 2)) *
			JitterSpan / 65536 - JitterMaximumCm;
		uint8 CandidateBytes[4]{
			static_cast<uint8>(Candidate), static_cast<uint8>(Candidate >> 8), 0, 0,
		};
		FAcBiomeDressingPlacement& Placement = OutPlacements.AddDefaulted_GetRef();
		Placement.ZoneId = Zone;
		Placement.PlacementKey = AcbcDomainHash("MattekarBiomeCompactPlacementV1", {
			AcbcDigestView(ArtifactIdentity), MakeArrayView(WordBytes, 4),
			MakeArrayView(CandidateBytes, 4),
		});
		Placement.QualityRank = AcbcDomainHash("MattekarBiomeCompactQualityV1", {
			AcbcDigestView(Placement.PlacementKey),
		});
		Placement.ProfileKey = TEXT("profile/temperate");
		Placement.SpeciesKey = TEXT("species/short-grass");
		Placement.Landblock = Landblock;
		Placement.Layer = EAcBiomeDressingLayer::Micro;
		Placement.CandidateCellX = FineX / SubcellsPerParent;
		Placement.CandidateCellY = FineY / SubcellsPerParent;
		Placement.LocalXcm = FineX * FineCellCm + FineCellCm / 2 + JitterX;
		Placement.LocalYcm = FineY * FineCellCm + FineCellCm / 2 + JitterY;
		Placement.LocalZcm = Block.BaseZcm + Block.HeightDeltasCm[HeightIndex++];
		// Select the same baked terrain triangle used by the exact center height.
		// AC Y is reflected only by MakeLocalTransform; frame selection stays in AC space.
		constexpr int32 TerrainCellCm = FineCellCm * SubcellsPerParent;
		const uint32 Cell = Placement.CandidateCellY * 8 + Placement.CandidateCellX;
		const int32 CellXcm = Placement.LocalXcm % TerrainCellCm;
		const int32 CellYcm = Placement.LocalYcm % TerrainCellCm;
		const bool bSplit = (Block.SurfaceFrames[Cell >> 3] & (1u << (Cell & 7))) != 0;
		const bool bFirstTriangle = bSplit ? CellXcm + CellYcm <= TerrainCellCm : CellYcm <= CellXcm;
		const uint32 FrameOffset = SurfaceSplitBytes + (Cell * 2 + (bFirstTriangle ? 0 : 1)) * 4;
		Placement.PitchTurnI16 = static_cast<int16>(AcbcReadU16(Block.SurfaceFrames.GetData() + FrameOffset));
		Placement.RollTurnI16 = static_cast<int16>(AcbcReadU16(Block.SurfaceFrames.GetData() + FrameOffset + 2));
		const double Scale = MinimumScale + static_cast<double>(Seed.Bytes[8]) / 255.0 *
			(MaximumScale - MinimumScale);
		Placement.ScaleQ16_16 = FMath::RoundHalfFromZero(Scale * 65536.0);
		Placement.YawTurnI16 = AcbcCandidateYaw(Seed);
		Placement.ResponseClass = EAcBiomeResponseClass::MicroAggregate;
		Placement.Flags = AcBiomePlacementFlags::FineStaticClearance |
			AcBiomePlacementFlags::RemasteredOnly;
		Placement.Variation01 = static_cast<float>(Seed.Bytes[11]) / 255.0f;
	}
	if (HeightIndex != Block.AcceptedCount)
	{
		OutError = TEXT("ACBC height stream has trailing values");
		OutPlacements.Reset();
		return false;
	}
	return true;
}
