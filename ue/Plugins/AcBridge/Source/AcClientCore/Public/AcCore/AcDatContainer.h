#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AcCore
{
	struct FDatEntry
	{
		uint32_t Offset = 0;
		uint32_t Size = 0;
		bool bIsCompressed = false;
		uint16_t Version = 0;
		uint32_t Date = 0;
		uint32_t Iteration = 0;
		// The record comes from the active server's DAT overlay (AcDatOverlay.h), not from the file.
		bool bInOverlay = false;
	};

	// Opens the file read-only and indexes its directory. Open a container before sharing
	// it between threads. Record reads can run concurrently.
	// Containers of the same unchanged file share one index, which goes away with the last of them.
	class FDatContainer final
	{
	public:
		/**
		 * The DAT with the active server overlay's records for a DAT of its file name (AcDatOverlay.h) laid over
		 * it: patched records replace or add to the file's, purged ones are gone. The overlay is read once,
		 * here; records a server sends later need a fresh Open.
		 */
		AC_CORE_API bool Open(const std::filesystem::path& Path);
		/** The installed file alone, without any overlay. */
		AC_CORE_API bool OpenInstalled(const std::filesystem::path& Path);
		/** One record of the installed file, found by a directory search instead of indexing the whole file. */
		AC_CORE_API static bool ReadInstalledRecord(const std::filesystem::path& Path, uint32_t Id,
			std::vector<uint8_t>& OutBytes, size_t MaxBytes = static_cast<size_t>(-1));
		const FDatEntry* FindEntry(uint32_t Id) const;
		std::vector<uint32_t> GetIds() const;
		/**
		 * The record's bytes; false when it is missing, malformed, or larger than MaxBytes (its stored size, or for a
		 * compressed record the size it declares, checked before it is inflated).
		 */
		AC_CORE_API bool ReadBytes(uint32_t Id, std::vector<uint8_t>& OutBytes,
			size_t MaxBytes = static_cast<size_t>(-1)) const;
	private:
		using FIndex = std::map<uint32_t, FDatEntry>;

		std::shared_ptr<const FIndex> FindOrLoadIndex(const std::filesystem::path& Path, uint32_t RootOffset) const;
		bool OpenFile(const std::filesystem::path& Path, uint32_t& OutRootOffset);
		bool ReadAt(uint64_t Offset, uint8_t* OutBytes, size_t Size) const;
		bool ReadOverlayAt(uint64_t Offset, uint8_t* OutBytes, size_t Size) const;
		bool ReadChain(uint32_t Offset, size_t Size, std::vector<uint8_t>& OutBytes) const;
		bool LoadDirectory(uint32_t Offset, unsigned Depth, std::unordered_set<uint32_t>& Visited, FIndex& OutIndex) const;
		bool SearchDirectory(uint32_t RootOffset, uint32_t Id, FDatEntry& OutEntry) const;
		bool ReadStored(const FDatEntry& Entry, uint32_t Id, std::vector<uint8_t>& OutStored) const;

		mutable std::ifstream File;
		mutable std::ifstream OverlayFile;
		mutable std::mutex FileMutex;
		uint64_t FileLength = 0;
		size_t BlockSize = 0;
		// The installed file's index, shared; null for a file without a directory.
		std::shared_ptr<const FIndex> Installed;
		// This container's own entries and removals, laid over the installed index.
		FIndex OverlayEntries;
		std::unordered_set<uint32_t> RemovedIds;
		// Payload offsets in OverlayFile of the entries flagged bInOverlay.
		std::unordered_map<uint32_t, uint64_t> OverlayOffsets;
	};
}
