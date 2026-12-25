#include "AcRuntimeContentArchive.h"

#include "AcDomainProfile.h"

#include "AcBridgeLog.h"
#include "Algo/Sort.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	constexpr uint64 HeaderBytes = 256;
	constexpr uint64 EntryBytes = 96;
	constexpr uint64 RecordAlignment = 64;
	constexpr uint64 MaxArchiveBytes = 64ull * 1024ull * 1024ull * 1024ull;
	constexpr uint64 MaxRecords = 2000000;
	constexpr uint64 MaxRecordBytes = static_cast<uint64>(MAX_int32);
	constexpr ANSICHAR Magic[] = "ACARCH01";
	constexpr ANSICHAR GeneratorContract[] =
		"mattekar.runtime-content-archive.v1;header=256;entry=96;alignment=64;codec=none";
	constexpr uint8 GeneratorIdentity[32] = {
		0x77,0x76,0x89,0x87,0x4a,0xa4,0x4b,0x87,0xb6,0x96,0x1f,0x05,0x69,0x35,0x5e,0xe9,
		0xff,0x1d,0xe7,0x32,0x19,0x61,0x7f,0x7e,0xad,0xb5,0xf3,0xd5,0xa3,0x98,0xb6,0x9c};

	uint16 ReadLittle16(const uint8* Data)
	{
		return static_cast<uint16>(Data[0]) |
			(static_cast<uint16>(Data[1]) << 8);
	}

	uint32 ReadLittle32(const uint8* Data)
	{
		return static_cast<uint32>(Data[0]) |
			(static_cast<uint32>(Data[1]) << 8) |
			(static_cast<uint32>(Data[2]) << 16) |
			(static_cast<uint32>(Data[3]) << 24);
	}

	uint64 ReadLittle64(const uint8* Data)
	{
		uint64 Result = 0;
		for (int32 Index = 0; Index < 8; ++Index)
		{
			Result |= static_cast<uint64>(Data[Index]) << (Index * 8);
		}
		return Result;
	}

	uint64 Align(uint64 Value)
	{
		return (Value + RecordAlignment - 1) / RecordAlignment * RecordAlignment;
	}

	bool Fail(FString& OutError, const FString& Message)
	{
		OutError = Message;
		return false;
	}

	bool ReadAt(IFileHandle& File, uint64 Offset, void* Data, int64 Bytes)
	{
		return Bytes >= 0 && File.Seek(Offset) &&
			File.Read(static_cast<uint8*>(Data), Bytes);
	}

	bool IsZero(const uint8* Data, uint64 Bytes)
	{
		for (uint64 Index = 0; Index < Bytes; ++Index)
		{
			if (Data[Index] != 0)
			{
				return false;
			}
		}
		return true;
	}

	bool IsKnownKind(uint16 Kind)
	{
		return Kind >= static_cast<uint16>(EAcRuntimeContentKind::Texture2D) &&
			Kind <= static_cast<uint16>(EAcRuntimeContentKind::OriginalViewEntitySphere);
	}

	bool KeyLess(
		EAcRuntimeContentKind LeftKind, uint32 LeftSourceId, uint32 LeftVariant,
		EAcRuntimeContentKind RightKind, uint32 RightSourceId, uint32 RightVariant)
	{
		if (LeftKind != RightKind)
		{
			return static_cast<uint16>(LeftKind) < static_cast<uint16>(RightKind);
		}
		if (LeftSourceId != RightSourceId)
		{
			return LeftSourceId < RightSourceId;
		}
		return LeftVariant < RightVariant;
	}

	bool HashBytes(const uint8* Data, uint64 Bytes, uint8 OutDigest[SHA256_DIGEST_LENGTH])
	{
		return Bytes <= static_cast<uint64>(MAX_int32) &&
			SHA256(Data, static_cast<size_t>(Bytes), OutDigest) != nullptr;
	}

	bool CheckZeroRange(IFileHandle& File, uint64 Offset, uint64 Bytes)
	{
		if (Bytes == 0)
		{
			return true;
		}
		if (Bytes > RecordAlignment)
		{
			return false;
		}
		uint8 Buffer[RecordAlignment]{};
		return ReadAt(File, Offset, Buffer, static_cast<int64>(Bytes)) &&
			IsZero(Buffer, Bytes);
	}
}

/** The open archives' verified indexes, by path and header. Weak: an index lives as long as a reader holds it, so an archive
 *  replaced on disk is read afresh once its readers are gone, and at once when its header differs. */
struct FAcRuntimeContentArchive::FOpenIndexes
{
	struct FOpen
	{
		TStaticArray<uint8, SHA256_DIGEST_LENGTH> HeaderDigest;
		TWeakPtr<const FIndex, ESPMode::ThreadSafe> Index;
	};
	FCriticalSection Mutex;
	TMap<FString, FOpen> ByPath;

	static FOpenIndexes& Get()
	{
		static FOpenIndexes Indexes;
		return Indexes;
	}
	TSharedPtr<const FIndex, ESPMode::ThreadSafe> Find(const FString& Path, const uint8* HeaderDigest)
	{
		FScopeLock Lock(&Mutex);
		const FOpen* Open = ByPath.Find(Path);
		return Open && FMemory::Memcmp(Open->HeaderDigest.GetData(), HeaderDigest, SHA256_DIGEST_LENGTH) == 0
			? Open->Index.Pin() : nullptr;
	}
	void Add(const FString& Path, const uint8* HeaderDigest, const TSharedRef<const FIndex, ESPMode::ThreadSafe>& Index)
	{
		FScopeLock Lock(&Mutex);
		FOpen& Open = ByPath.FindOrAdd(Path);
		FMemory::Memcpy(Open.HeaderDigest.GetData(), HeaderDigest, SHA256_DIGEST_LENGTH);
		Open.Index = Index;
	}
};

TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>
FAcRuntimeContentArchive::Load(const FString& Path, FString& OutError)
{
	OutError.Reset();
	const double StartSeconds = FPlatformTime::Seconds();
	uint8 ContractDigest[SHA256_DIGEST_LENGTH]{};
	if (!HashBytes(reinterpret_cast<const uint8*>(GeneratorContract),
			sizeof(GeneratorContract) - 1, ContractDigest) ||
		FMemory::Memcmp(ContractDigest, GeneratorIdentity, SHA256_DIGEST_LENGTH) != 0)
	{
		Fail(OutError, TEXT("runtime content reader generator contract is internally inconsistent"));
		return nullptr;
	}
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	TUniquePtr<IFileHandle> File(PlatformFile.OpenRead(*Path));
	if (!File)
	{
		Fail(OutError, FString::Printf(TEXT("runtime content archive is missing: %s"), *Path));
		return nullptr;
	}
	const int64 SignedFileBytes = File->Size();
	if (SignedFileBytes < static_cast<int64>(HeaderBytes) ||
		static_cast<uint64>(SignedFileBytes) > MaxArchiveBytes)
	{
		Fail(OutError, TEXT("runtime content archive size is outside supported bounds"));
		return nullptr;
	}
	const uint64 FileBytes = static_cast<uint64>(SignedFileBytes);

	uint8 Header[HeaderBytes]{};
	if (!ReadAt(*File, 0, Header, HeaderBytes))
	{
		Fail(OutError, TEXT("runtime content archive header is truncated"));
		return nullptr;
	}
	if (FMemory::Memcmp(Header, Magic, 8) != 0)
	{
		Fail(OutError, TEXT("runtime content archive magic is invalid"));
		return nullptr;
	}
	if (ReadLittle16(Header + 8) != 1 || ReadLittle16(Header + 10) != 0)
	{
		Fail(OutError, TEXT("runtime content archive version is unsupported"));
		return nullptr;
	}
	if (ReadLittle32(Header + 12) != HeaderBytes ||
		ReadLittle32(Header + 16) != EntryBytes || ReadLittle32(Header + 20) != 0)
	{
		Fail(OutError, TEXT("runtime content archive structure is unsupported"));
		return nullptr;
	}
	const uint64 HeaderFileBytes = ReadLittle64(Header + 24);
	const uint64 IndexOffset = ReadLittle64(Header + 32);
	const uint64 IndexSize = ReadLittle64(Header + 40);
	const uint64 DataOffset = ReadLittle64(Header + 48);
	const uint64 DataBytes = ReadLittle64(Header + 56);
	const uint64 RecordCount = ReadLittle64(Header + 64);
	if (HeaderFileBytes != FileBytes || RecordCount == 0 || RecordCount > MaxRecords ||
		IndexOffset != HeaderBytes || IndexSize != RecordCount * EntryBytes ||
		IndexSize > static_cast<uint64>(MAX_int32))
	{
		Fail(OutError, TEXT("runtime content archive header extents are invalid"));
		return nullptr;
	}
	const uint64 ExpectedDataOffset = Align(IndexOffset + IndexSize);
	if (DataOffset != ExpectedDataOffset || DataOffset > FileBytes ||
		DataBytes != FileBytes - DataOffset || !IsZero(Header + 232, 24))
	{
		Fail(OutError, TEXT("runtime content archive data extent or reserved bytes are invalid"));
		return nullptr;
	}
	if (IsZero(Header + 72, 32) ||
		FMemory::Memcmp(Header + 104, GeneratorIdentity, 32) != 0)
	{
		Fail(OutError, TEXT("runtime content archive identity or generator contract is invalid"));
		return nullptr;
	}
	uint8 Digest[SHA256_DIGEST_LENGTH]{};
	if (!HashBytes(Header, 200, Digest) ||
		FMemory::Memcmp(Digest, Header + 200, SHA256_DIGEST_LENGTH) != 0)
	{
		Fail(OutError, TEXT("runtime content archive header SHA-256 mismatch"));
		return nullptr;
	}

	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Result =
		MakeShared<FAcRuntimeContentArchive, ESPMode::ThreadSafe>();
	Result->ArchivePath = Path;
	FMemory::Memcpy(Result->SourceIdentity.GetData(), Header + 72, 32);
	const TSharedPtr<const FIndex, ESPMode::ThreadSafe> OpenIndex = FOpenIndexes::Get().Find(Path, Header + 200);
	const bool bReused = OpenIndex.IsValid();
	if (OpenIndex)
	{
		Result->SharedIndex = OpenIndex;
	}
	else
	{
		TArray<uint8> IndexBytes;
		IndexBytes.SetNumUninitialized(static_cast<int32>(IndexSize));
		if (!ReadAt(*File, IndexOffset, IndexBytes.GetData(), IndexBytes.Num()))
		{
			Fail(OutError, TEXT("runtime content archive index is truncated"));
			return nullptr;
		}
		if (!HashBytes(IndexBytes.GetData(), IndexSize, Digest) ||
			FMemory::Memcmp(Digest, Header + 136, SHA256_DIGEST_LENGTH) != 0)
		{
			Fail(OutError, TEXT("runtime content archive index SHA-256 mismatch"));
			return nullptr;
		}
		// The data-region digest (header offset 168) is deliberately not recomputed here: Read verifies
		// every record against its own index digest, so a corrupt record fails at first use, and
		// activation SHA-256-validates a Local set's artifacts before committing it. Hashing the
		// whole data region per open cost seconds of game-thread time per launch (issue #1930).
		if (!CheckZeroRange(*File, IndexOffset + IndexSize,
			DataOffset - IndexOffset - IndexSize))
		{
			Fail(OutError, TEXT("runtime content archive index padding is non-zero"));
			return nullptr;
		}

		TSharedRef<FIndex, ESPMode::ThreadSafe> Parsed = MakeShared<FIndex, ESPMode::ThreadSafe>();
		Parsed->Reserve(static_cast<int32>(RecordCount));
		uint64 ExpectedOffset = DataOffset;
		for (uint64 Number = 0; Number < RecordCount; ++Number)
		{
			const uint8* Entry = IndexBytes.GetData() + Number * EntryBytes;
			const uint16 RawKind = ReadLittle16(Entry);
			const uint16 Flags = ReadLittle16(Entry + 2);
			const uint32 SourceId = ReadLittle32(Entry + 4);
			const uint32 Variant = ReadLittle32(Entry + 8);
			const uint32 Codec = ReadLittle32(Entry + 12);
			const uint64 Offset = ReadLittle64(Entry + 16);
			const uint64 StoredBytes = ReadLittle64(Entry + 24);
			const uint64 RawBytes = ReadLittle64(Entry + 32);
			const uint32 Alignment = ReadLittle32(Entry + 40);
			const uint32 Reserved = ReadLittle32(Entry + 44);
			if (!IsKnownKind(RawKind) || Flags != 0 || Codec != 0 ||
				Alignment != RecordAlignment || Reserved != 0 || !IsZero(Entry + 80, 16) ||
				StoredBytes == 0 || StoredBytes != RawBytes || StoredBytes > MaxRecordBytes)
			{
				Fail(OutError, FString::Printf(
					TEXT("runtime content archive entry %llu is unsupported"), Number));
				return nullptr;
			}
			const EAcRuntimeContentKind Kind = static_cast<EAcRuntimeContentKind>(RawKind);
			if (Parsed->Num() > 0)
			{
				const FEntry& Previous = Parsed->Last();
				if (!KeyLess(Previous.Kind, Previous.SourceId, Previous.Variant,
					Kind, SourceId, Variant))
				{
					Fail(OutError, TEXT("runtime content archive keys are duplicated or unsorted"));
					return nullptr;
				}
			}
			ExpectedOffset = Align(ExpectedOffset);
			if (Offset != ExpectedOffset || Offset > FileBytes || Offset % RecordAlignment != 0 ||
				StoredBytes > FileBytes - Offset)
			{
				Fail(OutError, FString::Printf(
					TEXT("runtime content archive entry %llu has an invalid extent"), Number));
				return nullptr;
			}
			// Inter-record padding is not read back: nothing consumes it, and one seek + read per
			// record scattered across a multi-GB archive is its own cold-start cost.
			FEntry& Added = Parsed->AddDefaulted_GetRef();
			Added.Kind = Kind;
			Added.SourceId = SourceId;
			Added.Variant = Variant;
			Added.Offset = Offset;
			Added.StoredBytes = StoredBytes;
			FMemory::Memcpy(Added.Digest.GetData(), Entry + 48, 32);
			ExpectedOffset = Offset + StoredBytes;
		}
		if (ExpectedOffset != FileBytes)
		{
			Fail(OutError, TEXT("runtime content archive has unindexed trailing data"));
			return nullptr;
		}
		Result->SharedIndex = Parsed;
		FOpenIndexes::Get().Add(Path, Header + 200, Parsed);
	}
	Result->File = MoveTemp(File);
	UE_LOG(LogAcRuntimeContent, Log,
		TEXT("runtime content archive opened: %s (%llu records, %.1f MB) in %.1f ms%s"),
		*FPaths::GetCleanFilename(Path), RecordCount,
		static_cast<double>(FileBytes) / (1024.0 * 1024.0),
		(FPlatformTime::Seconds() - StartSeconds) * 1000.0, bReused ? TEXT(" (index already open)") : TEXT(""));
	return Result;
}

TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> FAcRuntimeContentArchive::Layer(
	const TArray<TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe>>& InLayers, FString& OutError)
{
	OutError.Reset();
	if (InLayers.IsEmpty() || InLayers.Contains(nullptr))
	{
		Fail(OutError, TEXT("a layered runtime content archive needs loaded layers"));
		return nullptr;
	}
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Result = MakeShared<FAcRuntimeContentArchive, ESPMode::ThreadSafe>();
	Result->Layers = InLayers;
	Result->ArchivePath = InLayers[0]->ArchivePath;
	TSharedRef<FIndex, ESPMode::ThreadSafe> Merged = MakeShared<FIndex, ESPMode::ThreadSafe>();
	TArray<uint8> Identities;
	for (int32 LayerIndex = 0; LayerIndex < InLayers.Num(); ++LayerIndex)
	{
		const FAcRuntimeContentArchive& Source = *InLayers[LayerIndex];
		Identities.Append(Source.SourceIdentity.GetData(), Source.SourceIdentity.Num());
		for (const FEntry& Entry : Source.Entries())
		{
			FEntry& Copy = Merged->Add_GetRef(Entry);
			// A layer of a layered view reads from its own owner, which itself may be layered.
			Copy.Layer = LayerIndex;
		}
	}
	// Put the earliest layer first for duplicate keys without a stable sort of the full index.
	Algo::Sort(*Merged, [](const FEntry& Left, const FEntry& Right)
	{
		if (Left.Kind == Right.Kind && Left.SourceId == Right.SourceId && Left.Variant == Right.Variant)
		{
			return Left.Layer < Right.Layer;
		}
		return KeyLess(Left.Kind, Left.SourceId, Left.Variant, Right.Kind, Right.SourceId, Right.Variant);
	});
	int32 Kept = 0;
	for (int32 Index = 0; Index < Merged->Num(); ++Index)
	{
		const FEntry& Entry = (*Merged)[Index];
		if (Kept > 0)
		{
			const FEntry& Previous = (*Merged)[Kept - 1];
			if (Previous.Kind == Entry.Kind && Previous.SourceId == Entry.SourceId && Previous.Variant == Entry.Variant)
			{
				continue;
			}
		}
		(*Merged)[Kept++] = Entry;
	}
	Merged->SetNum(Kept);
	Result->SharedIndex = Merged;
	uint8 Digest[SHA256_DIGEST_LENGTH]{};
	if (!HashBytes(Identities.GetData(), Identities.Num(), Digest))
	{
		Fail(OutError, TEXT("layered runtime content archive identity could not be hashed"));
		return nullptr;
	}
	FMemory::Memcpy(Result->SourceIdentity.GetData(), Digest, SHA256_DIGEST_LENGTH);
	return Result;
}

const FAcRuntimeContentArchive::FEntry* FAcRuntimeContentArchive::FindEntry(
	EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const
{
	int32 Low = 0;
	int32 High = Entries().Num();
	while (Low < High)
	{
		const int32 Middle = Low + (High - Low) / 2;
		const FEntry& Candidate = Entries()[Middle];
		if (KeyLess(Candidate.Kind, Candidate.SourceId, Candidate.Variant,
			Kind, SourceId, Variant))
		{
			Low = Middle + 1;
		}
		else
		{
			High = Middle;
		}
	}
	if (Low >= Entries().Num())
	{
		return nullptr;
	}
	const FEntry& Entry = Entries()[Low];
	if (Entry.Kind != Kind || Entry.SourceId != SourceId || Entry.Variant != Variant)
	{
		return nullptr;
	}
	return &Entry;
}

#if WITH_DEV_AUTOMATION_TESTS
const FString* FAcRuntimeContentArchive::FindRecordArchivePath(
	EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const
{
	const FEntry* Entry = FindEntry(Kind, SourceId, Variant);
	if (!Entry)
	{
		return nullptr;
	}
	return Entry->Layer == INDEX_NONE ? &ArchivePath :
		Layers[Entry->Layer]->FindRecordArchivePath(Kind, SourceId, Variant);
}
#endif

bool FAcRuntimeContentArchive::Contains(
	EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant) const
{
	return FindEntry(Kind, SourceId, Variant) != nullptr;
}

void FAcRuntimeContentArchive::EnumerateVariants(
	EAcRuntimeContentKind Kind, uint32 SourceId, TArray<uint32>& OutVariants) const
{
	OutVariants.Reset();
	// Lower bound at (Kind, SourceId, 0): the first entry not ordered before it (same binary search as
	// FindEntry, but against Variant 0 so we land on the start of the (Kind, SourceId) run).
	int32 Low = 0;
	int32 High = Entries().Num();
	while (Low < High)
	{
		const int32 Middle = Low + (High - Low) / 2;
		const FEntry& Candidate = Entries()[Middle];
		if (KeyLess(Candidate.Kind, Candidate.SourceId, Candidate.Variant, Kind, SourceId, 0u))
		{
			Low = Middle + 1;
		}
		else
		{
			High = Middle;
		}
	}
	for (int32 Index = Low; Index < Entries().Num(); ++Index)
	{
		const FEntry& Entry = Entries()[Index];
		if (Entry.Kind != Kind || Entry.SourceId != SourceId)
		{
			break;  // left the contiguous (Kind, SourceId) run
		}
		OutVariants.Add(Entry.Variant);
	}
}

void FAcRuntimeContentArchive::EnumerateRecords(
	EAcRuntimeContentKind Kind, TArray<TPair<uint32, uint32>>& OutSourceIdAndVariant) const
{
	OutSourceIdAndVariant.Reset();
	// Lower bound at (Kind, 0, 0), then the contiguous run of this kind (the index is sorted by
	// (Kind, SourceId, Variant), the same order FindEntry searches).
	int32 Low = 0;
	int32 High = Entries().Num();
	while (Low < High)
	{
		const int32 Middle = Low + (High - Low) / 2;
		const FEntry& Candidate = Entries()[Middle];
		if (KeyLess(Candidate.Kind, Candidate.SourceId, Candidate.Variant, Kind, 0u, 0u))
		{
			Low = Middle + 1;
		}
		else
		{
			High = Middle;
		}
	}
	for (int32 Index = Low; Index < Entries().Num(); ++Index)
	{
		const FEntry& Entry = Entries()[Index];
		if (Entry.Kind != Kind)
		{
			break;
		}
		OutSourceIdAndVariant.Emplace(Entry.SourceId, Entry.Variant);
	}
}

bool FAcRuntimeContentArchive::GetStoredBytes(
	EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant,
	uint64& OutStoredBytes, FString& OutError) const
{
	OutStoredBytes = 0;
	OutError.Reset();
	const FEntry* Entry = FindEntry(Kind, SourceId, Variant);
	if (Entry == nullptr)
	{
		return Fail(OutError, TEXT("runtime content record is not present"));
	}
	OutStoredBytes = Entry->StoredBytes;
	return true;
}

bool FAcRuntimeContentArchive::Read(
	EAcRuntimeContentKind Kind, uint32 SourceId, uint32 Variant,
	TArray<uint8>& OutPayload, FString& OutError) const
{
	OutPayload.Reset();
	OutError.Reset();
	const FEntry* Entry = FindEntry(Kind, SourceId, Variant);
	if (Entry == nullptr)
	{
		return Fail(OutError, TEXT("runtime content record is not present"));
	}
	if (Entry->Layer != INDEX_NONE)
	{
		return Layers[Entry->Layer]->Read(Kind, SourceId, Variant, OutPayload, OutError);
	}
	OutPayload.SetNumUninitialized(static_cast<int32>(Entry->StoredBytes));
	uint8 Digest[SHA256_DIGEST_LENGTH]{};
	// A read on the game thread waits for the disk, and for any worker reading through the same handle.
	const bool bProfile = IsInGameThread() && AcDomainProfile::IsEnabled();
	{
		AcDomainProfile::FStep Step(TEXT("archive read"), bProfile);
		FScopeLock Lock(&FileMutex);
		if (!File || !ReadAt(*File, Entry->Offset, OutPayload.GetData(), OutPayload.Num()))
		{
			OutPayload.Reset();
			return Fail(OutError, TEXT("runtime content record read failed"));
		}
	}
	AcDomainProfile::FStep HashStep(TEXT("archive hash"), bProfile);
	if (!HashBytes(OutPayload.GetData(), Entry->StoredBytes, Digest) ||
		FMemory::Memcmp(Digest, Entry->Digest.GetData(), SHA256_DIGEST_LENGTH) != 0)
	{
		OutPayload.Reset();
		return Fail(OutError, TEXT("runtime content record SHA-256 mismatch"));
	}
	return true;
}
