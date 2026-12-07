#pragma once

#include <array>
#include <cstdint>

namespace AcCore
{
	constexpr std::array<uint32_t, 23> ArchiveHashBucketCounts = {
		11, 23, 47, 89, 191, 383, 761, 1531, 3067, 6143, 12281, 24571, 49139, 98299,
		196597, 393209, 786431, 1572853, 3145721, 6291449, 12582893, 25165813, 50331599
	};
}
