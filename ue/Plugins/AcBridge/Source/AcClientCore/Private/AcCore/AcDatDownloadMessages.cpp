#include "AcCore/AcDatDownloadMessages.h"

#include "AcCore/AcByteReader.h"

#include <utility>

namespace AcCore
{
	static bool ReadExpectedDatMessageType(FByteReader& Reader, uint32_t ExpectedType)
	{
		uint32_t Type = 0;
		return Reader.ReadU32(Type) && Type == ExpectedType;
	}

	static bool ReadDatFileStamp(FByteReader& Reader, uint64_t& OutStamp)
	{
		uint32_t Low = 0;
		uint32_t High = 0;
		if (!Reader.ReadU32(Low) || !Reader.ReadU32(High))
		{
			return false;
		}
		OutStamp = (static_cast<uint64_t>(High) << 32u) | Low;
		return true;
	}

	static bool ReadWordList(FByteReader& Reader, std::vector<uint32_t>& OutWords)
	{
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / sizeof(uint32_t))
		{
			return false;
		}
		OutWords.resize(Count);
		for (uint32_t& Word : OutWords)
		{
			Reader.ReadU32(Word);
		}
		return true;
	}

	static bool ReadIterationSet(FByteReader& Reader, std::vector<FDddIterationSpan>& OutIterations)
	{
		constexpr uint32_t MaximumIterations = 100000;
		constexpr uint32_t RunBit = 0x80000000u;
		constexpr uint32_t SingletonSignBit = 0x40000000u;
		uint32_t RemainingIterations = 0;
		if (!Reader.ReadU32(RemainingIterations) || RemainingIterations > MaximumIterations)
		{
			return false;
		}

		while (RemainingIterations > 0)
		{
			uint32_t Token = 0;
			if (!Reader.ReadU32(Token))
			{
				return false;
			}

			FDddIterationSpan Span{};
			if ((Token & RunBit) != 0)
			{
				Span.Count = 0u - Token;
				if (Span.Count > RemainingIterations || !Reader.ReadU32(Span.FirstIteration))
				{
					return false;
				}
			}
			else
			{
				Span.FirstIteration = (Token & SingletonSignBit) != 0 ? Token | RunBit : Token;
				Span.Count = 1;
			}

			OutIterations.push_back(Span);
			RemainingIterations -= Span.Count;
		}
		return true;
	}

	static bool ReadTaggedIterationList(FByteReader& Reader, std::vector<FDddTaggedIterations>& OutLists)
	{
		constexpr size_t MinimumTaggedIterationBytes = 12;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / MinimumTaggedIterationBytes)
		{
			return false;
		}
		OutLists.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			FDddTaggedIterations& Tagged = OutLists.emplace_back();
			if (!ReadDatFileStamp(Reader, Tagged.DatFileStamp) || !ReadIterationSet(Reader, Tagged.Iterations))
			{
				return false;
			}
		}
		return true;
	}

	static bool ReadMissingIterationList(FByteReader& Reader, std::vector<FDddMissingIteration>& OutIterations)
	{
		constexpr size_t MinimumMissingIterationBytes = 20;
		uint32_t Count = 0;
		if (!Reader.ReadU32(Count) || Count > Reader.GetRemaining() / MinimumMissingIterationBytes)
		{
			return false;
		}
		OutIterations.reserve(Count);
		for (uint32_t Index = 0; Index < Count; ++Index)
		{
			FDddMissingIteration& Missing = OutIterations.emplace_back();
			if (!ReadDatFileStamp(Reader, Missing.DatFileStamp) ||
				!Reader.ReadU32(Missing.Iteration) ||
				!ReadWordList(Reader, Missing.DownloadIds) ||
				!ReadWordList(Reader, Missing.PurgeIds))
			{
				return false;
			}
		}
		return true;
	}

	bool DecodeDddError(const uint8_t* Message, size_t Size, FDddError& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedDatMessageType(Reader, DddErrorMessageType) ||
			!Reader.ReadU32(OutMessage.DataType) ||
			!Reader.ReadU32(OutMessage.DataId) ||
			!Reader.ReadU32(OutMessage.Error))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeDddInterrogation(const uint8_t* Message, size_t Size, FDddInterrogation& OutMessage)
	{
		FByteReader Reader(Message, Size);
		if (!ReadExpectedDatMessageType(Reader, DddInterrogationMessageType) ||
			!Reader.ReadU32(OutMessage.ServerRegion) ||
			!Reader.ReadU32(OutMessage.NameRuleLanguage) ||
			!Reader.ReadU32(OutMessage.ProductId) ||
			!ReadWordList(Reader, OutMessage.SupportedLanguages))
		{
			OutMessage = {};
			return false;
		}
		return true;
	}

	bool DecodeDddInterrogationResponse(const uint8_t* Message, size_t Size, FDddInterrogationResponse& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FDddInterrogationResponse Decoded{};
		if (!ReadExpectedDatMessageType(Reader, DddInterrogationResponseMessageType) ||
			!Reader.ReadU32(Decoded.ClientLanguage) ||
			!ReadTaggedIterationList(Reader, Decoded.InstalledIterations) ||
			!ReadTaggedIterationList(Reader, Decoded.WireSecondIterationList) ||
			!Reader.ReadU32(Decoded.WireFinalWord))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeDddBegin(const uint8_t* Message, size_t Size, FDddBegin& OutMessage)
	{
		FByteReader Reader(Message, Size);
		FDddBegin Decoded{};
		if (!ReadExpectedDatMessageType(Reader, DddBeginMessageType) ||
			!Reader.ReadU32(Decoded.ExpectedDataBytes) ||
			!ReadMissingIterationList(Reader, Decoded.MissingIterations))
		{
			OutMessage = {};
			return false;
		}
		OutMessage = std::move(Decoded);
		return true;
	}

	bool DecodeDddEnd(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedDatMessageType(Reader, DddEndMessageType);
	}

	bool DecodeDddStatus(const uint8_t* Message, size_t Size)
	{
		FByteReader Reader(Message, Size);
		return ReadExpectedDatMessageType(Reader, DddStatusMessageType);
	}
}
