#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free (ADR 0059 section 2). See re/wire/login-messages.md.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace AcCore
{
	constexpr uint32_t DddDataMessageType = 0xF7E2u;
	constexpr uint32_t DddRequestDataMessageType = 0xF7E3u;
	constexpr uint32_t DddErrorMessageType = 0xF7E4u;
	constexpr uint32_t DddInterrogationMessageType = 0xF7E5u;
	constexpr uint32_t DddInterrogationResponseMessageType = 0xF7E6u;
	constexpr uint32_t DddBeginMessageType = 0xF7E7u;
	constexpr uint32_t DddEndMessageType = 0xF7EAu;
	constexpr uint32_t DddStatusMessageType = 0xF7EBu;
	constexpr uint32_t DddHiFiProductFlag = 0x04u;

	enum class EWorldDatRecordType : uint32_t
	{
		LandBlock = 1,
		LandBlockInfo = 2,
		EnvCell = 3,
	};

	struct FDddWorldRequest
	{
		EWorldDatRecordType Type = EWorldDatRecordType::EnvCell;
		uint32_t Id = 0;
	};

	struct FDddError
	{
		uint32_t DataType = 0;
		uint32_t DataId = 0;
		uint32_t Error = 0;
	};

	struct FDddInterrogation
	{
		uint32_t ServerRegion = 0;
		uint32_t NameRuleLanguage = 0;
		uint32_t ProductId = 0;
		std::vector<uint32_t> SupportedLanguages;
	};

	/** Consecutive iteration values starting at FirstIteration, held as 32-bit values. */
	struct FDddIterationSpan
	{
		uint32_t FirstIteration = 0;
		uint32_t Count = 0;
	};

	struct FDddTaggedIterations
	{
		uint64_t DatFileStamp = 0;
		std::vector<FDddIterationSpan> Iterations;
	};

	struct FDddInterrogationResponse
	{
		uint32_t ClientLanguage = 0;
		std::vector<FDddTaggedIterations> InstalledIterations;
		std::vector<FDddTaggedIterations> WireSecondIterationList;
		uint32_t WireFinalWord = 0;
	};

	struct FDddMissingIteration
	{
		uint64_t DatFileStamp = 0;
		uint32_t Iteration = 0;
		std::vector<uint32_t> DownloadIds;
		std::vector<uint32_t> PurgeIds;
	};

	struct FDddBegin
	{
		uint32_t ExpectedDataBytes = 0;
		std::vector<FDddMissingIteration> MissingIterations;
	};

	/**
	 * One patched DAT record (0xF7E2). Contents are the record exactly as a DAT stores it: raw bytes, or when
	 * bCompressed is set, the u32 uncompressed size and a zlib stream of a compressed DAT entry.
	 */
	struct FDddData
	{
		uint64_t DatFileStamp = 0;
		uint32_t DataType = 0;
		uint32_t DataId = 0;
		uint32_t Iteration = 0;
		bool bCompressed = false;
		uint32_t PackVersion = 0;
		std::vector<uint8_t> Contents;
	};

	/** Decode a complete message. Wrong types and truncation reset the output. Trailing bytes are ignored. */
	AC_CORE_API bool DecodeDddError(const uint8_t* Message, size_t Size, FDddError& OutMessage);
	AC_CORE_API bool DecodeDddInterrogation(const uint8_t* Message, size_t Size, FDddInterrogation& OutMessage);
	bool DecodeDddInterrogationResponse(const uint8_t* Message, size_t Size, FDddInterrogationResponse& OutMessage);
	AC_CORE_API bool DecodeDddBegin(const uint8_t* Message, size_t Size, FDddBegin& OutMessage);
	AC_CORE_API bool DecodeDddData(const uint8_t* Message, size_t Size, FDddData& OutMessage);
	AC_CORE_API bool DecodeDddEnd(const uint8_t* Message, size_t Size);
	bool DecodeDddStatus(const uint8_t* Message, size_t Size);

	/** A bare mostly consecutive integer set, as a DAT's 0xFFFF0001 iteration record stores it. */
	AC_CORE_API bool DecodeDddIterationSet(const uint8_t* Bytes, size_t Size, std::vector<FDddIterationSpan>& OutIterations);
	/** The whole message with its opcode; false when a set holds more than the 100000 iterations a reader accepts. */
	AC_CORE_API bool EncodeDddInterrogationResponse(const FDddInterrogationResponse& Message, std::vector<uint8_t>& OutMessage);
}
