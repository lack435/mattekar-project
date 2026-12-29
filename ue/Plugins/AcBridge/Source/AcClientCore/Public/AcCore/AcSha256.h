#pragma once

#include "AcCore/AcCoreApi.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace AcCore
{
	using FSha256Digest = std::array<uint8_t, 32>;

	/** FIPS 180-4 SHA-256 over bytes that arrive in pieces. */
	class FSha256 final
	{
	public:
		AC_CORE_API void Update(const uint8_t* Bytes, size_t Size);
		/** The digest of everything given so far; the object is spent afterwards. */
		AC_CORE_API FSha256Digest Finish();

	private:
		void AddBlock(const uint8_t* Block);

		std::array<uint32_t, 8> State{0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
			0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u};
		std::array<uint8_t, 64> Buffer{};
		uint64_t Length = 0;
	};

	AC_CORE_API FSha256Digest ComputeSha256(const uint8_t* Bytes, size_t Size);
}
