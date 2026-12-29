#pragma once

#include "AcCore/AcDatOverlay.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>

// The overlay file format (AcDatOverlay.cpp), shared by the active overlay and a server world set's install.
namespace AcCore
{
	constexpr size_t DatOverlayRecordHeaderSize = 14;

	enum class EDatOverlayRecordKind : uint8_t
	{
		Stored = 1,
		Purged = 2,
		IterationApplied = 3,
	};

	struct FDatOverlayRecord
	{
		uint64_t PayloadOffset = 0;
		uint32_t Size = 0;
		uint32_t Iteration = 0;
		bool bCompressed = false;
		bool bPurged = false;
	};

	const char* GetDatOverlayFileName(EDatOverlayFile File);
	std::array<uint8_t, DatOverlayRecordHeaderSize> EncodeDatOverlayRecordHeader(EDatOverlayRecordKind Kind, uint32_t Id,
		uint32_t Iteration, bool bCompressed, uint32_t Size);
	struct FDatOverlayFileContents
	{
		uint64_t Length = 0;
		std::map<uint32_t, FDatOverlayRecord> Records;
		std::set<uint32_t> AppliedIterations;
	};
	/**
	 * Index an overlay file no one has open, ready to append at its Length: a missing one is created, a torn tail cut
	 * off and one this account cannot write replaced by a copy, as an activation does.
	 */
	bool LoadDatOverlayFile(const std::filesystem::path& Path, FDatOverlayFileContents& OutContents);
}
