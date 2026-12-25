#include "AcRegionalPageFile.h"

#include "HAL/FileManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Crc.h"
#include "Misc/ScopeLock.h"

// Twice what a stream realizes in a frame, so that reading keeps up without many workers waiting for the one file.
static constexpr int32 AcRegionalPageReadLimit = 4;

TSharedPtr<FAcRegionalPageFile, ESPMode::ThreadSafe> FAcRegionalPageFile::Open(const FString& Path, uint32& OutMagic)
{
	OutMagic = 0;
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path));
	if (!File || File->TotalSize() <= HeaderBytes)
	{
		return nullptr;
	}
	uint32 Checksum = 0;
	*File << OutMagic;
	File->Seek(HeaderBytes - sizeof(Checksum));
	*File << Checksum;
	TArray<uint8> Chunk;
	Chunk.SetNumUninitialized(1024 * 1024);
	uint32 Crc = 0;
	for (int64 Remaining = File->TotalSize() - HeaderBytes; Remaining > 0 && !File->IsError();)
	{
		const int64 Count = FMath::Min<int64>(Remaining, Chunk.Num());
		File->Serialize(Chunk.GetData(), Count);
		Crc = FCrc::MemCrc32(Chunk.GetData(), static_cast<int32>(Count), Crc);
		Remaining -= Count;
	}
	if (File->IsError() || Crc != Checksum)
	{
		return nullptr;
	}
	File->Seek(HeaderBytes);
	TSharedRef<FAcRegionalPageFile, ESPMode::ThreadSafe> Opened = MakeShared<FAcRegionalPageFile, ESPMode::ThreadSafe>();
	Opened->File = MoveTemp(File);
	return Opened;
}

TArray<uint8> FAcRegionalPageFile::ReadPage(int64 Offset, int64 Size)
{
	TArray<uint8> Bytes;
	FScopeLock Lock(&Mutex);
	if (Offset < 0 || Size <= 0 || Size > MAX_int32 || Offset + Size > File->TotalSize())
	{
		return Bytes;
	}
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	File->Seek(Offset);
	File->Serialize(Bytes.GetData(), Size);
	if (File->IsError())
	{
		// One failed read must not fail every later page.
		File->ClearError();
		Bytes.Empty();
	}
	return Bytes;
}

bool FAcRegionalPageFile::PollPage(FPageRead& Read, int64 Offset, int64 Size, int32& InOutReads)
{
	if (!Read.IsValid())
	{
		if (InOutReads >= AcRegionalPageReadLimit)
		{
			return false;
		}
		Read = UE::Tasks::Launch(UE_SOURCE_LOCATION, [File = AsShared(), Offset, Size]()
		{
			return File->ReadPage(Offset, Size);
		}, UE::Tasks::ETaskPriority::BackgroundHigh);
	}
	++InOutReads;
	return Read.IsCompleted();
}
