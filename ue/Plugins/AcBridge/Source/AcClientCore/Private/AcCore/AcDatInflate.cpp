#include "AcDatInflate.h"

#include "AcCore/AcByteReader.h"
#include <algorithm>
#include <array>
#include <utility>

namespace AcCore
{
	// RFC 1950 wraps the RFC 1951 bit stream in a header and an Adler-32 trailer.
	class FDeflateBits final
	{
	public:
		FDeflateBits(const uint8_t* Data, size_t Size) : Reader(Data, Size) {}

		uint32_t Read(unsigned Count)
		{
			while (Available < Count)
			{
				uint8_t Byte = 0;
				if (!Reader.ReadU8(Byte))
				{
					return 0;
				}
				Buffer |= static_cast<uint32_t>(Byte) << Available;
				Available += 8;
			}
			const uint32_t Value = Buffer & ((1u << Count) - 1);
			Buffer >>= Count;
			Available -= Count;
			return Value;
		}

		void Align()
		{
			Read(Available % 8);
		}

		bool IsValid() const { return !Reader.HasFailed(); }
		bool IsAtEnd() const { return IsValid() && !Reader.GetRemaining(); }

	private:
		FByteReader Reader;
		uint32_t Buffer = 0;
		unsigned Available = 0;
	};

	// Canonical codes are stored by length, then symbol. Codes arrive most significant
	// bit first even though the rest of the stream's fields arrive least significant bit first.
	class FDeflateCodes final
	{
	public:
		bool Build(const uint8_t* Lengths, size_t Count, bool bAllowIncomplete)
		{
			for (size_t Index = 0; Index < Count; ++Index)
			{
				++Counts[Lengths[Index]];
			}
			Counts[0] = 0;
			std::array<size_t, 16> Next{};
			int Slots = 1;
			size_t Offset = 0;
			for (size_t Length = 1; Length < Counts.size(); ++Length)
			{
				Slots = 2 * Slots - static_cast<int>(Counts[Length]);
				if (Slots < 0)
				{
					return false;
				}
				Next[Length] = Offset;
				Offset += Counts[Length];
			}
			if (Slots && (!bAllowIncomplete || Offset != Counts[1]))
			{
				return false;
			}
			for (size_t Index = 0; Index < Count; ++Index)
			{
				if (Lengths[Index])
				{
					Symbols[Next[Lengths[Index]]++] = static_cast<uint16_t>(Index);
				}
			}
			return true;
		}

		int Read(FDeflateBits& Bits) const
		{
			uint32_t Code = 0;
			uint32_t First = 0;
			uint32_t Offset = 0;
			for (size_t Length = 1; Length < Counts.size(); ++Length)
			{
				Code = (Code << 1) | Bits.Read(1);
				if (!Bits.IsValid())
				{
					break;
				}
				if (Code >= First && Code - First < Counts[Length])
				{
					return Symbols[Offset + Code - First];
				}
				Offset += Counts[Length];
				First = (First + Counts[Length]) << 1;
			}
			return -1;
		}

	private:
		std::array<uint32_t, 16> Counts{};
		std::array<uint16_t, 288> Symbols{};
	};

	static bool ReadDynamicCodes(FDeflateBits& Bits, FDeflateCodes& OutLiteral, FDeflateCodes& OutDistance)
	{
		const uint32_t LiteralCount = Bits.Read(5) + 257;
		const uint32_t DistanceCount = Bits.Read(5) + 1;
		const uint32_t ControlCount = Bits.Read(4) + 4;
		if (LiteralCount > 286)
		{
			return false;
		}
		static constexpr std::array<unsigned, 19> Order{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
		std::array<uint8_t, 19> ControlLengths{};
		for (size_t Index = 0; Index < ControlCount; ++Index)
		{
			ControlLengths[Order[Index]] = static_cast<uint8_t>(Bits.Read(3));
		}
		FDeflateCodes Control;
		if (!Bits.IsValid() || !Control.Build(ControlLengths.data(), ControlLengths.size(), false))
		{
			return false;
		}

		std::array<uint8_t, 286 + 32> Lengths{};
		const size_t Count = LiteralCount + DistanceCount;
		size_t Index = 0;
		while (Index < Count)
		{
			const int Length = Control.Read(Bits);
			if (Length < 0 || (Length == 16 && !Index))
			{
				return false;
			}
			if (Length < 16)
			{
				Lengths[Index++] = static_cast<uint8_t>(Length);
				continue;
			}
			static constexpr std::array<unsigned, 3> RepeatBits{2, 3, 7};
			static constexpr std::array<unsigned, 3> RepeatBase{3, 3, 11};
			const size_t Repeat = RepeatBase[Length - 16] + Bits.Read(RepeatBits[Length - 16]);
			if (!Bits.IsValid() || Repeat > Count - Index)
			{
				return false;
			}
			const uint8_t RepeatedLength = Length == 16 ? Lengths[Index - 1] : 0;
			std::fill_n(Lengths.data() + Index, Repeat, RepeatedLength);
			Index += Repeat;
		}
		return Lengths[256] && OutLiteral.Build(Lengths.data(), LiteralCount, true) &&
			OutDistance.Build(Lengths.data() + LiteralCount, DistanceCount, true);
	}

	static bool BuildFixedCodes(FDeflateCodes& OutLiteral, FDeflateCodes& OutDistance)
	{
		std::array<uint8_t, 288> LiteralLengths{};
		std::fill_n(LiteralLengths.begin(), 144, uint8_t{8});
		std::fill_n(LiteralLengths.begin() + 144, 112, uint8_t{9});
		std::fill_n(LiteralLengths.begin() + 256, 24, uint8_t{7});
		std::fill_n(LiteralLengths.begin() + 280, 8, uint8_t{8});
		std::array<uint8_t, 32> DistanceLengths{};
		DistanceLengths.fill(5);
		return OutLiteral.Build(LiteralLengths.data(), LiteralLengths.size(), false) &&
			OutDistance.Build(DistanceLengths.data(), DistanceLengths.size(), false);
	}

	static bool InflateCoded(FDeflateBits& Bits, bool bFixed, size_t Size, size_t Window,
		std::vector<uint8_t>& OutBytes)
	{
		FDeflateCodes Literal;
		FDeflateCodes Distance;
		if (!(bFixed ? BuildFixedCodes(Literal, Distance) : ReadDynamicCodes(Bits, Literal, Distance)))
		{
			return false;
		}
		for (;;)
		{
			const int Symbol = Literal.Read(Bits);
			if (Symbol < 0 || Symbol > 285)
			{
				return false;
			}
			if (Symbol == 256)
			{
				return true;
			}
			if (Symbol < 256)
			{
				if (OutBytes.size() == Size)
				{
					return false;
				}
				OutBytes.push_back(static_cast<uint8_t>(Symbol));
				continue;
			}
			static constexpr std::array<unsigned, 29> LengthBase{
				3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
				35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
			const unsigned LengthCode = static_cast<unsigned>(Symbol - 257);
			const unsigned LengthBits = LengthCode < 8 || LengthCode == 28 ? 0 : (LengthCode - 4) / 4;
			const size_t Length = LengthBase[LengthCode] + Bits.Read(LengthBits);
			const int DistanceCode = Distance.Read(Bits);
			if (DistanceCode < 0 || DistanceCode > 29 || Length > Size - OutBytes.size())
			{
				return false;
			}
			const unsigned DistanceBits = DistanceCode < 4 ? 0 : static_cast<unsigned>(DistanceCode / 2 - 1);
			const size_t Start = DistanceCode < 4 ? static_cast<unsigned>(DistanceCode) : (2u + (DistanceCode & 1u)) << DistanceBits;
			const size_t Back = Start + 1 + Bits.Read(DistanceBits);
			if (!Bits.IsValid() || Back > OutBytes.size() || Back > Window)
			{
				return false;
			}
			for (size_t Index = 0; Index < Length; ++Index)
			{
				OutBytes.push_back(OutBytes[OutBytes.size() - Back]);
			}
		}
	}

	static bool InflateStored(FDeflateBits& Bits, size_t Size, std::vector<uint8_t>& OutBytes)
	{
		Bits.Align();
		const size_t Length = Bits.Read(16);
		if ((Length ^ 0xFFFF) != Bits.Read(16) || Length > Size - OutBytes.size())
		{
			return false;
		}
		for (size_t Index = 0; Index < Length && Bits.IsValid(); ++Index)
		{
			OutBytes.push_back(static_cast<uint8_t>(Bits.Read(8)));
		}
		return Bits.IsValid();
	}

	bool InflateDatRecord(const std::vector<uint8_t>& Stored, std::vector<uint8_t>& OutBytes)
	{
		if (Stored.size() < 10)
		{
			return false;
		}
		FByteReader Header(Stored.data(), Stored.size());
		uint32_t Size = 0;
		uint8_t Method = 0;
		uint8_t Flags = 0;
		Header.ReadU32(Size);
		Header.ReadU8(Method);
		Header.ReadU8(Flags);
		const unsigned WindowCode = Method >> 4;
		if ((Method & 0x0F) != 8 || WindowCode > 7 || (Flags & 0x20) ||
			((Method << 8) | Flags) % 31 != 0)
		{
			return false;
		}
		const size_t Window = size_t{256} << WindowCode;
		FDeflateBits Bits(Stored.data() + Header.GetPosition(), Stored.size() - 10);
		std::vector<uint8_t> Bytes;
		bool bFinal = false;
		do
		{
			bFinal = Bits.Read(1) != 0;
			const uint32_t Type = Bits.Read(2);
			if (Type == 3 || !(Type == 0 ? InflateStored(Bits, Size, Bytes) :
				InflateCoded(Bits, Type == 1, Size, Window, Bytes)))
			{
				return false;
			}
		} while (!bFinal);
		if (!Bits.IsAtEnd() || Bytes.size() != Size)
		{
			return false;
		}
		uint32_t Low = 1;
		uint32_t High = 0;
		for (const uint8_t Byte : Bytes)
		{
			Low = (Low + Byte) % 65521;
			High = (High + Low) % 65521;
		}
		const std::array<uint8_t, 4> Checksum{
			static_cast<uint8_t>(High >> 8), static_cast<uint8_t>(High),
			static_cast<uint8_t>(Low >> 8), static_cast<uint8_t>(Low)};
		if (!std::equal(Checksum.begin(), Checksum.end(), Stored.end() - 4))
		{
			return false;
		}
		OutBytes = std::move(Bytes);
		return true;
	}
}
