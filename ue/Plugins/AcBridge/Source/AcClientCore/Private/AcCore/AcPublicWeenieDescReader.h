#pragma once

#include <cstdint>

namespace AcCore
{
	class FByteReader;
	struct FPublicWeenieDesc;
	struct FRestrictionDatabase;

	// A zero base selects the compressed weenie class ID format.
	bool ReadCompressedObjectId(FByteReader& Reader, uint32_t Base, uint32_t& OutId);
	bool ReadPublicWeenieDesc(FByteReader& Reader, FPublicWeenieDesc& OutDesc);
	bool ReadRestrictions(FByteReader& Reader, FRestrictionDatabase& OutDatabase);
}
