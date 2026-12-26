#pragma once

#include "AcCore/AcDatContainer.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace AcCore
{
	/**
	 * The active overlay's records to lay over the installed index of the DAT named like DatPath (AcDatOverlay.cpp):
	 * a stored record is an entry flagged bInOverlay that replaces or adds one, a purged one a removed id. Returns the
	 * overlay file the entries' payloads are read from, or an empty path when there is no stored record.
	 */
	std::filesystem::path MergeActiveDatOverlay(const std::filesystem::path& DatPath,
		std::map<uint32_t, FDatEntry>& OutEntries, std::unordered_set<uint32_t>& OutRemovedIds,
		std::unordered_map<uint32_t, uint64_t>& OutOffsets);
}
