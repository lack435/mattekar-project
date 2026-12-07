#pragma once

#include "AcCore/AcCoreApi.h"

// Engine-free (ADR 0059 section 2). See re/wire/login-messages.md.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace AcCore
{
	constexpr uint32_t DddDataMessageType = 0xF7E2u;
	constexpr uint32_t DddErrorMessageType = 0xF7E4u;
	constexpr uint32_t DddInterrogationMessageType = 0xF7E5u;
	constexpr uint32_t DddInterrogationResponseMessageType = 0xF7E6u;
	constexpr uint32_t DddBeginMessageType = 0xF7E7u;
	constexpr uint32_t DddEndMessageType = 0xF7EAu;
	constexpr uint32_t DddStatusMessageType = 0xF7EBu;
	constexpr uint32_t DddHiFiProductFlag = 0x04u;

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

	/** Decode a complete message. Wrong types and truncation reset the output. Trailing bytes are ignored. */
	AC_CORE_API bool DecodeDddError(const uint8_t* Message, size_t Size, FDddError& OutMessage);
	AC_CORE_API bool DecodeDddInterrogation(const uint8_t* Message, size_t Size, FDddInterrogation& OutMessage);
	bool DecodeDddInterrogationResponse(const uint8_t* Message, size_t Size, FDddInterrogationResponse& OutMessage);
	AC_CORE_API bool DecodeDddBegin(const uint8_t* Message, size_t Size, FDddBegin& OutMessage);
	AC_CORE_API bool DecodeDddEnd(const uint8_t* Message, size_t Size);
	bool DecodeDddStatus(const uint8_t* Message, size_t Size);
}
