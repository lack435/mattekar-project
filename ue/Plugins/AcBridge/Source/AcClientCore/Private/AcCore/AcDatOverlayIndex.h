#pragma once

#include "AcCore/AcDatContainer.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <unordered_map>

namespace AcCore
{
	/**
	 * Lay the active overlay's records for the DAT named like DatPath over its entries (AcDatOverlay.cpp): a stored
	 * record replaces or adds an entry flagged bInOverlay, a purged one removes it. Returns the overlay file the
	 * flagged entries' payloads are read from, or an empty path when no stored record was laid over.
	 */
	std::filesystem::path MergeActiveDatOverlay(const std::filesystem::path& DatPath,
		std::map<uint32_t, FDatEntry>& InOutEntries, std::unordered_map<uint32_t, uint64_t>& OutOffsets);
}
