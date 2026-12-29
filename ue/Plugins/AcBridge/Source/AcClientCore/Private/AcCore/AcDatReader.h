#pragma once

#include "AcCore/AcByteReader.h"
#include "AcCore/AcPhysicsDat.h"

#include <cstring>
#include <string>

namespace AcCore
{
	// The objects of one block or one room. The most in retail: 616 and 231.
	inline constexpr size_t MaximumStaticObjects = 8192;
	// What a 16-bit id can tell apart.
	inline constexpr size_t MaximumShortIds = 65536;

	class FDatReader final
	{
	public:
		FDatReader(const uint8_t* Bytes, size_t Size) : Reader(Bytes, Size) {}

		uint8_t U8() { uint8_t Value = 0; Reader.ReadU8(Value); return Value; }
		uint16_t U16() { uint16_t Value = 0; Reader.ReadU16(Value); return Value; }
		uint32_t U32() { uint32_t Value = 0; Reader.ReadU32(Value); return Value; }
		float Float() { float Value = 0; Reader.ReadF32(Value); return Value; }
		int16_t I16()
		{
			const uint16_t Bits = U16();
			int16_t Value = 0;
			std::memcpy(&Value, &Bits, sizeof(Value));
			return Value;
		}
		int32_t I32()
		{
			const uint32_t Bits = U32();
			int32_t Value = 0;
			std::memcpy(&Value, &Bits, sizeof(Value));
			return Value;
		}

		uint32_t PackedCount()
		{
			const uint32_t First = U8();
			if (First < 0x80)
			{
				return First;
			}
			const uint32_t High = (First << 8) | U8();
			return (First & 0x40) ? ((High & 0x3FFF) << 16) | U16() : High & 0x7FFF;
		}

		size_t Count(uint32_t Value, size_t MinimumSize)
		{
			if (Value > 0x7FFFFFFF || Value > Reader.GetRemaining() / MinimumSize)
			{
				bInvalid = true;
				return 0;
			}
			return Value;
		}
		size_t Count(size_t MinimumSize) { return Count(U32(), MinimumSize); }
		/**
		 * Count for lists that cost the game more than their bytes: objects, collision parts, map entries. Records can
		 * come from a server, and one the size of a texture would hold millions of them.
		 */
		size_t LimitedCount(size_t MinimumSize, size_t Maximum)
		{
			const size_t Value = Count(MinimumSize);
			bInvalid |= Value > Maximum;
			return Value > Maximum ? 0 : Value;
		}

		void Skip(size_t Size)
		{
			const uint8_t* Unused = nullptr;
			Reader.ReadBytes(Size, Unused);
		}
		void Align() { Reader.AlignToFour(); }
		void SkipPackedString()
		{
			const uint16_t ShortSize = U16();
			const size_t Size = ShortSize == 0xFFFF ? U32() : ShortSize;
			Skip(Size);
			Align();
		}
		// A packed string's bytes up to its first NUL, as the client reads it as a C string.
		std::string PackedString()
		{
			const uint16_t ShortSize = U16();
			const size_t Size = ShortSize == 0xFFFF ? U32() : ShortSize;
			const uint8_t* Bytes = nullptr;
			std::string Text;
			if (Reader.ReadBytes(Size, Bytes) && Bytes)
			{
				Text.assign(reinterpret_cast<const char*>(Bytes), Size);
				Text.resize(std::strlen(Text.c_str()));
			}
			Align();
			return Text;
		}
		FByteReader& GetByteReader() { return Reader; }
		bool IsValid() const { return !bInvalid && !Reader.HasFailed(); }
		bool IsComplete() const { return IsValid() && !Reader.GetRemaining(); }

		FDatVector Vector() { return {Float(), Float(), Float()}; }
		FDatFrame Frame() { return {Vector(), Float(), Float(), Float(), Float()}; }
		FDatSphere Sphere() { return {Vector(), Float()}; }

	private:
		FByteReader Reader;
		bool bInvalid = false;
	};

	// Reads past one animation hook; false when its type is unknown or it does not fit.
	bool SkipDatAnimationHook(FDatReader& Reader);
	bool ReadDatRegionHeights(FDatReader& Reader, std::array<float, 256>& OutHeights);
	// The region record's game-time and sky parts, read past without keeping them.
	void SkipDatRegionGameTime(FDatReader& Reader);
	void SkipDatRegionSky(FDatReader& Reader);
}
