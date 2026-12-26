#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Serialization/Archive.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

/**
 * A biome tier's page file (magic, 32-byte source identity, checksum, pages). Its streams read a page when a
 * landblock needs it: the wetland file alone is 385 MB, too much to keep in memory for the session.
 */
class FAcRegionalPageFile final : public TSharedFromThis<FAcRegionalPageFile, ESPMode::ThreadSafe>
{
public:
	static constexpr int64 HeaderBytes = 40;
	using FPageRead = UE::Tasks::TTask<TArray<uint8>>;

	/** Opens the file and checks its checksum. Null if missing or damaged. */
	static TSharedPtr<FAcRegionalPageFile, ESPMode::ThreadSafe> Open(const FString& Path, uint32& OutMagic);

	/** The file, at its first page, for walking the page headers. Only before the first page is asked for. */
	FArchive& GetArchive() const { return *File; }

	/** A page's payload; empty if the file does not hold it all or cannot be read. Any thread. */
	TArray<uint8> ReadPage(int64 Offset, int64 Size);

	/**
	 * Starts Read on a worker if it is not under way and few others are, and says whether it is done. InOutReads
	 * counts the reads this update has seen, so that a caller polls every page it wants with one counter.
	 */
	bool PollPage(FPageRead& Read, int64 Offset, int64 Size, int32& InOutReads);

	/** PollPage for a page that the worker also unpacks: Decode takes the payload (empty if it cannot be read). */
	template <typename ResultType, typename DecodeType>
	bool PollPage(UE::Tasks::TTask<ResultType>& Read, int64 Offset, int64 Size, int32& InOutReads, DecodeType&& Decode)
	{
		if (!Read.IsValid())
		{
			if (InOutReads >= ReadLimit)
			{
				return false;
			}
			Read = UE::Tasks::Launch(UE_SOURCE_LOCATION,
				[File = AsShared(), Offset, Size, Decode = Forward<DecodeType>(Decode)]() -> ResultType
			{
				return Decode(File->ReadPage(Offset, Size));
			}, UE::Tasks::ETaskPriority::BackgroundHigh);
		}
		++InOutReads;
		return Read.IsCompleted();
	}

private:
	// Twice what a stream realizes in a frame, so that reading keeps up without many workers waiting for the one file.
	static constexpr int32 ReadLimit = 4;

	FCriticalSection Mutex;
	TUniquePtr<FArchive> File;
};
