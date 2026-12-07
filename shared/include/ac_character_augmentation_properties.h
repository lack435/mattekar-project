#pragma once

#include <stdint.h>

namespace AcCharacterCatalog
{
	// Stable catalog IDs mapped to supported client integer qualities. Catalog ID 41 is unused.
	inline constexpr uint32_t AugmentationProperties[] = {
		218, 219, 220, 221, 222, 223, 224, 225, 226, 227, 228, 229, 230, 231,
		232, 233, 234, 235, 236, 237, 238, 240, 241, 242, 243, 244, 245, 246,
		294, 295, 296, 297, 298, 299, 300, 301, 302, 309, 310, 326, 328,
	};

	inline constexpr uint32_t AugmentationCatalogId(uint32_t Index)
	{
		return Index < 40u ? Index + 1u : Index + 2u;
	}
}
