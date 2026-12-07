#pragma once

#include "AcCore/AcPlayerDescription.h"

namespace AcCore
{
	class FByteReader;

	bool ReadPlayerOptions(FByteReader& Reader, FPlayerDescriptionOptions& OutOptions);
	bool AppendPlayerOptions(std::vector<uint8_t>& Message, const FPlayerDescriptionOptions& Options);
	bool ReadGameplayOptionsArchive(FByteReader& Reader, FPlayerDescriptionGameplayOptions& OutOptions);
	bool AppendGameplayOptionsArchive(std::vector<uint8_t>& Bytes, const FPlayerDescriptionGameplayOptions& Options,
		bool bPreserveWire);
}
