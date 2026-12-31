#include "MattekarContentBootstrapSources.h"

#include "MattekarContentBootstrapFiles.h"
#include "MattekarContentBootstrapRecords.h"
#include "Containers/StaticArray.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace MattekarContentBootstrapPrivate
{

static constexpr TCHAR LocalSourceIndexName[] = TEXT("sources.json");
static constexpr TCHAR EditorLocalSourceIndexName[] = TEXT("editor-sources.json");
static constexpr const TCHAR* LocalSourceDatFiles[] = {
	TEXT("client_portal.dat"), TEXT("client_cell_1.dat"),
	TEXT("client_highres.dat"), TEXT("client_local_English.dat")};
static constexpr const TCHAR* LocalSourceOverlayFiles[] = {
	TEXT("client_portal.ovl"), TEXT("client_cell_1.ovl"), TEXT("client_local_English.ovl")};

static bool IsLocalSourceKey(const FString& Key)
{
	TArray<FString> Parts;
	Key.ParseIntoArray(Parts, TEXT("-"), false);
	if (Parts.Num() != 4 || !IsLowerHex64(Parts.Last()))
	{
		return false;
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		uint32 Iteration = 0;
		if (!LexTryParseString(Iteration, *Parts[Index]) || (Index < 2 && Iteration == 0) ||
			Parts[Index] != FString::Printf(TEXT("%u"), Iteration))
		{
			return false;
		}
	}
	return true;
}

#if PLATFORM_WINDOWS
static bool ReadLocalSourceDirectoryId(const FString& Path, FILE_ID_INFO& OutId)
{
	const HANDLE Directory = CreateFileW(*ToWin32Path(Path), FILE_READ_ATTRIBUTES,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
		FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (Directory == INVALID_HANDLE_VALUE)
	{
		return false;
	}
	const bool bRead = GetFileInformationByHandleEx(Directory, FileIdInfo, &OutId, sizeof(OutId)) != 0;
	CloseHandle(Directory);
	return bRead;
}

static bool IsSameLocalSourceDirectory(FString Left, FString Right)
{
	FPaths::NormalizeDirectoryName(Left);
	FPaths::NormalizeDirectoryName(Right);
	if (Left.Equals(Right, ESearchCase::IgnoreCase))
	{
		return true;
	}
	// Setup and the launcher can spell the same directory differently. Match the
	// directory itself before checking the selected DAT files' current stamps.
	FILE_ID_INFO LeftId{};
	FILE_ID_INFO RightId{};
	return !Left.IsEmpty() && !Right.IsEmpty() &&
		ReadLocalSourceDirectoryId(Right, RightId) && ReadLocalSourceDirectoryId(Left, LeftId) &&
		LeftId.VolumeSerialNumber == RightId.VolumeSerialNumber &&
		FMemory::Memcmp(&LeftId.FileId, &RightId.FileId, sizeof(LeftId.FileId)) == 0;
}
#endif

static bool AreLocalSourceStampsCurrent(const TSharedPtr<FJsonObject>& Entry, const TCHAR* Field,
	const FString& Directory, TConstArrayView<const TCHAR*> Names, bool bOverlay)
{
	const TSharedPtr<FJsonObject>* Stamps = nullptr;
	if (!Entry->TryGetObjectField(Field, Stamps) || !Stamps || !*Stamps)
	{
		return false;
	}
#if PLATFORM_WINDOWS
	constexpr uint64 UnixEpochWindowsTicks = 116444736000000000ull;
	constexpr uint64 OverlayHeaderBytes = 8;
	int32 Matched = 0;
	for (const TCHAR* Name : Names)
	{
		WIN32_FILE_ATTRIBUTE_DATA Data{};
		const FString Path = ToWin32Path(Directory / Name);
		const bool bExists = GetFileAttributesExW(*Path, GetFileExInfoStandard, &Data) != 0;
		const uint64 Bytes = (static_cast<uint64>(Data.nFileSizeHigh) << 32) | Data.nFileSizeLow;
		if (bOverlay && (!bExists || Bytes <= OverlayHeaderBytes))
		{
			continue;
		}
		const uint64 Timestamp = (static_cast<uint64>(Data.ftLastWriteTime.dwHighDateTime) << 32) |
			Data.ftLastWriteTime.dwLowDateTime;
		const TSharedPtr<FJsonObject>* Stamp = nullptr;
		uint64 RecordedBytes = 0;
		uint64 RecordedNanoseconds = 0;
		FString Nanoseconds;
		if (!bExists || !(*Stamps)->TryGetObjectField(Name, Stamp) || !Stamp || !*Stamp ||
			!ExactUint64(*Stamp, TEXT("bytes"), RecordedBytes) || Bytes != RecordedBytes ||
			!(*Stamp)->TryGetStringField(TEXT("mtime_ns"), Nanoseconds) ||
			!LexTryParseString(RecordedNanoseconds, *Nanoseconds) ||
			RecordedNanoseconds % 100 != 0 || Timestamp < UnixEpochWindowsTicks ||
			Timestamp - UnixEpochWindowsTicks != RecordedNanoseconds / 100)
		{
			return false;
		}
		++Matched;
	}
	return Matched == (*Stamps)->Values.Num();
#else
	return false;
#endif
}

static bool HasIndexFile(const FString& Path)
{
#if PLATFORM_WINDOWS
	return GetFileAttributesW(*ToWin32Path(Path)) != INVALID_FILE_ATTRIBUTES;
#else
	return IFileManager::Get().FileExists(*Path);
#endif
}

bool HasLocalSourceIndex(const FString& LocalRoot)
{
	return HasIndexFile(LocalRoot / LocalSourceIndexName);
}

bool HasEditorLocalSourceIndex(const FString& LocalRoot)
{
	return HasIndexFile(LocalRoot / EditorLocalSourceIndexName);
}

#if PLATFORM_WINDOWS
/** The first bytes of a runtime archive: enough for its version, its size and the digests that name its base. */
static bool ReadArchiveHeader(const FString& SetRoot, const FString& Path, TStaticArray<uint8, 256>& OutHeader, uint64& OutBytes)
{
	HANDLE Handle = INVALID_HANDLE_VALUE;
	FString Error;
	if (!OpenContainedReadHandle(SetRoot, Path, Handle, Error))
	{
		return false;
	}
	LARGE_INTEGER Size{};
	DWORD Read = 0;
	const bool bRead = GetFileSizeEx(Handle, &Size) && ReadFile(Handle, OutHeader.GetData(), OutHeader.Num(), &Read, nullptr) &&
		Read == static_cast<DWORD>(OutHeader.Num());
	CloseHandle(Handle);
	OutBytes = static_cast<uint64>(Size.QuadPart);
	return bRead;
}

/** False when an archive in the slot's active set shares records (format 1.2, FAcRuntimeContentArchive) with a base that is
 *  missing or damaged: such a slot counts as not prepared, so Setup prepares it again (#10448). Any other fault is the
 *  bootstrap's to report. */
static bool HasSharedArchives(const FString& SlotRoot)
{
	TArray<uint8> Data;
	TSharedPtr<FJsonObject> Active;
	FString Error;
	FString SetPath;
	if (!ReadContainedFile(SlotRoot, SlotRoot / TEXT("active.json"), MaxRecordBytes, Data, Error) ||
		!ParseJson(Data, Active, Error) || !Active->TryGetStringField(TEXT("set_relative_path"), SetPath) ||
		!IsPortableRelative(SetPath))
	{
		return true;
	}
	const FString SetRoot = SlotRoot / SetPath;
	// A set never changes. Once its bases were found whole, whether they are still there is enough: the lobby asks often.
	static TMap<FString, TArray<FString>> CheckedBases;
	if (const TArray<FString>* const Bases = CheckedBases.Find(SetRoot))
	{
		for (const FString& Base : *Bases)
		{
			if (!HasIndexFile(Base))
			{
				return false;
			}
		}
		return true;
	}
	const FString Folder = SetRoot / TEXT("AcAssets");
	TArray<FString> Names;
	IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*.accontent")), true, false);
	TArray<FString> Bases;
	for (const FString& Name : Names)
	{
		constexpr int32 MinorVersionOffset = 10;
		constexpr int32 FileBytesOffset = 24;
		constexpr int32 HeaderDigestOffset = 200;
		constexpr int32 BaseIdOffset = 232;
		constexpr int32 BaseIdBytes = 24;
		TStaticArray<uint8, 256> Header{InPlace, 0};
		TStaticArray<uint8, 256> BaseHeader{InPlace, 0};
		uint64 Bytes = 0;
		if (!ReadArchiveHeader(SetRoot, Folder / Name, Header, Bytes) || Header[MinorVersionOffset] != 2)
		{
			continue;
		}
		const FString Base = Folder / TEXT("shared") / BytesToHexLower(Header.GetData() + BaseIdOffset, 8) + TEXT(".accontent");
		uint8 Digest[32]{};
		uint64 RecordedBytes = 0;
		if (!ReadArchiveHeader(SetRoot, Base, BaseHeader, Bytes) ||
			!Sha256Bytes(TArrayView<const uint8>(BaseHeader.GetData(), HeaderDigestOffset), Digest) ||
			FMemory::Memcmp(Digest, Header.GetData() + BaseIdOffset, BaseIdBytes) != 0)
		{
			return false;
		}
		FMemory::Memcpy(&RecordedBytes, BaseHeader.GetData() + FileBytesOffset, sizeof(RecordedBytes));
		if (RecordedBytes != Bytes)
		{
			return false;
		}
		Bases.Add(Base);
	}
	CheckedBases.Add(SetRoot, MoveTemp(Bases));
	return true;
}
#endif

static bool ReadIndexedSourceKey(const FString& LocalRoot, const TCHAR* IndexName, bool bHasDefault,
	const FString& DatDirectory, const FString& OverlayDirectory, FString& OutKey, FString& OutError,
	const FIsEarlierSlotUsable& IsEarlierSlotUsable)
{
	OutKey.Reset();
#if PLATFORM_WINDOWS
	if (DatDirectory.IsEmpty() && !bHasDefault)
	{
		return true;
	}
	TArray<uint8> Data;
	TSharedPtr<FJsonObject> Index;
	if (!ReadContainedFile(LocalRoot, LocalRoot / IndexName, MaxRecordBytes, Data, OutError) ||
		!ParseJson(Data, Index, OutError))
	{
		return false;
	}
	if (DatDirectory.IsEmpty())
	{
		if (!Index->TryGetStringField(TEXT("default"), OutKey) || !IsLocalSourceKey(OutKey))
		{
			OutError = TEXT("invalid default Local DAT source");
			return false;
		}
		return true;
	}
	const TArray<TSharedPtr<FJsonValue>>* Slots = nullptr;
	if (!Index->TryGetArrayField(TEXT("slots"), Slots))
	{
		OutError = TEXT("invalid Local DAT source index");
		return false;
	}
	FString BaseKey;
	FString EarlierKey;
	for (const TSharedPtr<FJsonValue>& Value : *Slots)
	{
		if (Value->Type != EJson::Object)
		{
			continue;
		}
		const TSharedPtr<FJsonObject>& Slot = Value->AsObject();
		FString Path;
		FString Key;
		if (!Slot->TryGetStringField(TEXT("dat"), Path) || !IsSameLocalSourceDirectory(Path, DatDirectory) ||
			!Slot->TryGetStringField(TEXT("key"), Key) || !IsLocalSourceKey(Key) ||
			!AreLocalSourceStampsCurrent(Slot, TEXT("dat_files"), DatDirectory, LocalSourceDatFiles, false) ||
			!HasSharedArchives(LocalRoot / Key))
		{
			continue;
		}
		if (Slot->HasTypedField<EJson::Null>(TEXT("overlay")))
		{
			BaseKey = MoveTemp(Key);
			continue;
		}
		if (!OverlayDirectory.IsEmpty() && Slot->TryGetStringField(TEXT("overlay"), Path) &&
			IsSameLocalSourceDirectory(Path, OverlayDirectory))
		{
			if (AreLocalSourceStampsCurrent(Slot, TEXT("overlay_files"), OverlayDirectory, LocalSourceOverlayFiles, true))
			{
				OutKey = MoveTemp(Key);
				return true;
			}
			if (IsEarlierSlotUsable && IsEarlierSlotUsable(LocalRoot / Key))
			{
				EarlierKey = MoveTemp(Key);
			}
		}
	}
	OutKey = EarlierKey.IsEmpty() ? MoveTemp(BaseKey) : MoveTemp(EarlierKey);
	return true;
#else
	return false;
#endif
}

bool ReadLocalSourceKey(const FString& LocalRoot, const FString& DatDirectory,
	const FString& OverlayDirectory, FString& OutKey, FString& OutError, const FIsEarlierSlotUsable& IsEarlierSlotUsable)
{
	return ReadIndexedSourceKey(LocalRoot, LocalSourceIndexName, true, DatDirectory, OverlayDirectory,
		OutKey, OutError, IsEarlierSlotUsable);
}

bool ReadEditorLocalSourceKey(const FString& LocalRoot, const FString& DatDirectory,
	const FString& OverlayDirectory, FString& OutKey, FString& OutError, const FIsEarlierSlotUsable& IsEarlierSlotUsable)
{
	return ReadIndexedSourceKey(LocalRoot, EditorLocalSourceIndexName, false, DatDirectory, OverlayDirectory,
		OutKey, OutError, IsEarlierSlotUsable);
}

}
