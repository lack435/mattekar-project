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

	static constexpr uint32_t MaximumIterations = 100000;
	static constexpr uint32_t RunBit = 0x80000000u;
	static constexpr uint32_t SingletonSignBit = 0x40000000u;

	static void WriteU32(std::vector<uint8_t>& Out, uint32_t Value)
	{
		for (uint32_t Shift = 0; Shift < 32u; Shift += 8u)
		{
			Out.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}

	static bool ReadIterationSet(FByteReader& Reader, std::vector<FDddIterationSpan>& OutIterations)
	{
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

	// Retail's writer (CMostlyConsecutiveIntSet) runs three or more consecutive values; a single value whose
	// bit 30 differs from bit 31 cannot survive the reader's sign extension, so it goes out as a run of one.
	static bool WriteIterationSet(std::vector<uint8_t>& Out, const std::vector<FDddIterationSpan>& Iterations)
	{
		uint64_t Count = 0;
		for (const FDddIterationSpan& Span : Iterations)
		{
			Count += Span.Count;
		}
		if (Count > MaximumIterations)
		{
			return false;
		}
		WriteU32(Out, static_cast<uint32_t>(Count));
		for (const FDddIterationSpan& Span : Iterations)
		{
			if (Span.Count >= 3u)
			{
				WriteU32(Out, 0u - Span.Count);
				WriteU32(Out, Span.FirstIteration);
				continue;
			}
			for (uint32_t Index = 0; Index < Span.Count; ++Index)
			{
				const uint32_t Value = Span.FirstIteration + Index;
				if (((Value & SingletonSignBit) != 0) == ((Value & RunBit) != 0))
				{
					WriteU32(Out, Value & ~RunBit);
				}
				else
				{
					WriteU32(Out, 0u - 1u);
					WriteU32(Out, Value);
				}
			}
		}
		return true;
	}

	static bool WriteTaggedIterationList(std::vector<uint8_t>& Out, const std::vector<FDddTaggedIterations>& Lists)
	{
		WriteU32(Out, static_cast<uint32_t>(Lists.size()));
		for (const FDddTaggedIterations& Tagged : Lists)
		{
			WriteU32(Out, static_cast<uint32_t>(Tagged.DatFileStamp));
			WriteU32(Out, static_cast<uint32_t>(Tagged.DatFileStamp >> 32u));
			if (!WriteIterationSet(Out, Tagged.Iterations))
			{
				return false;
			}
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

	bool DecodeDddData(const uint8_t* Message, size_t Size, FDddData& OutMessage)
	{
		// Packed: the compressed flag is one byte and the pack's length counts its own four bytes.
		FByteReader Reader(Message, Size);
		FDddData Decoded{};
		uint8_t Compressed = 0;
		uint32_t Length = 0;
		const uint8_t* Contents = nullptr;
		if (!ReadExpectedDatMessageType(Reader, DddDataMessageType) ||
			!ReadDatFileStamp(Reader, Decoded.DatFileStamp) ||
			!Reader.ReadU32(Decoded.DataType) ||
			!Reader.ReadU32(Decoded.DataId) ||
			!Reader.ReadU32(Decoded.Iteration) ||
			!Reader.ReadU8(Compressed) || Compressed > 1u ||
			!Reader.ReadU32(Decoded.PackVersion) ||
			!Reader.ReadU32(Length) || Length < 4u ||
			!Reader.ReadBytes(Length - 4u, Contents))
		{
			OutMessage = {};
			return false;
		}
		Decoded.bCompressed = Compressed != 0;
		Decoded.Contents.assign(Contents, Contents + (Length - 4u));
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

	bool DecodeDddIterationSet(const uint8_t* Bytes, size_t Size, std::vector<FDddIterationSpan>& OutIterations)
	{
		FByteReader Reader(Bytes, Size);
		std::vector<FDddIterationSpan> Decoded;
		if (!ReadIterationSet(Reader, Decoded))
		{
			OutIterations.clear();
			return false;
		}
		OutIterations = std::move(Decoded);
		return true;
	}

	bool EncodeDddInterrogationResponse(const FDddInterrogationResponse& Message, std::vector<uint8_t>& OutMessage)
	{
		std::vector<uint8_t> Encoded;
		WriteU32(Encoded, DddInterrogationResponseMessageType);
		WriteU32(Encoded, Message.ClientLanguage);
		if (!WriteTaggedIterationList(Encoded, Message.InstalledIterations) ||
			!WriteTaggedIterationList(Encoded, Message.WireSecondIterationList))
		{
			OutMessage.clear();
			return false;
		}
		WriteU32(Encoded, Message.WireFinalWord);
		OutMessage = std::move(Encoded);
		return true;
	}
}
