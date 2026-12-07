#pragma once

#include "AcCore/AcCoreApi.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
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
	};

	// Opens the file read-only and indexes its directory. Open a container before sharing
	// it between threads. Record reads can run concurrently.
	class FDatContainer final
	{
	public:
		AC_CORE_API bool Open(const std::filesystem::path& Path);
		const FDatEntry* FindEntry(uint32_t Id) const;
		std::vector<uint32_t> GetIds() const;
		/**
		 * The record's bytes; false when it is missing, malformed, or larger than MaxBytes (its stored size, or for a
		 * compressed record the size it declares, checked before it is inflated).
		 */
		AC_CORE_API bool ReadBytes(uint32_t Id, std::vector<uint8_t>& OutBytes,
			size_t MaxBytes = static_cast<size_t>(-1)) const;

	private:
		bool ReadAt(uint64_t Offset, uint8_t* OutBytes, size_t Size) const;
		bool ReadChain(uint32_t Offset, size_t Size, std::vector<uint8_t>& OutBytes) const;
		bool LoadDirectory(uint32_t Offset, unsigned Depth, std::unordered_set<uint32_t>& Visited);

		mutable std::ifstream File;
		mutable std::mutex FileMutex;
		uint64_t FileLength = 0;
		size_t BlockSize = 0;
		std::map<uint32_t, FDatEntry> Entries;
	};
}
