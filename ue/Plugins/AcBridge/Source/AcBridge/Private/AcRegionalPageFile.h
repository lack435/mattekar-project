#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/CriticalSection.h"
#include "Serialization/Archive.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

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

private:
	FCriticalSection Mutex;
	TUniquePtr<FArchive> File;
};
