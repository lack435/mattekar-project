#pragma once

// Engine-free (ADR 0059 section 2): standard headers only.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace AcCore
{
	/**
	 * A bounded little-endian reader over one game message. A read past the end fails, zeroes its
	 * output and marks the reader failed; every later read fails too, so a decoder can read a whole
	 * layout and check once. The host is x86 or x64, so the wire's little-endian values copy as is.
	 */
	class FByteReader
	{
	public:
		FByteReader(const uint8_t* InData, size_t InSize) : Data(InData), Size(InData ? InSize : 0u) {}

		bool ReadU8(uint8_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadI8(int8_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadU16(uint16_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadU32(uint32_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadI32(int32_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadI64(int64_t& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadF32(float& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }
		bool ReadF64(double& OutValue) { return ReadRaw(&OutValue, sizeof(OutValue)); }

		bool ReadBytes(size_t Count, const uint8_t*& OutBytes)
		{
			if (bFailed || GetRemaining() < Count)
			{
				OutBytes = nullptr;
				bFailed = true;
				return false;
			}
			OutBytes = Data ? Data + Offset : nullptr;
			Offset += Count;
			return true;
		}

		bool AlignToFour()
		{
			const uint8_t* Padding = nullptr;
			return ReadBytes((4u - (Offset % 4u)) % 4u, Padding);
		}

		size_t GetPosition() const { return Offset; }
		size_t GetRemaining() const { return Size - Offset; }
		bool HasFailed() const { return bFailed; }

	private:
		bool ReadRaw(void* OutBytes, size_t Count)
		{
			const uint8_t* Bytes = nullptr;
			if (!ReadBytes(Count, Bytes))
			{
				std::memset(OutBytes, 0, Count);
				return false;
			}
			std::memcpy(OutBytes, Bytes, Count);
			return true;
		}

		const uint8_t* Data = nullptr;
		size_t Size = 0;
		size_t Offset = 0;
		bool bFailed = false;
	};
}
