#pragma once

#include "AcCore/AcGameEnvelopes.h"

#include <string>
#include <variant>
#include <vector>

namespace AcCore
{
	enum class EBookEventType : uint32_t
	{
		Contents = 0x00B4u,
		AddPageResponse = 0x00B6u,
		DeletePageResponse = 0x00B7u,
		PageDataResponse = 0x00B8u
	};

	struct FBookPage
	{
		uint32_t AuthorId = 0;
		std::string AuthorName;
		std::string AuthorAccount;
		uint32_t WireFormatWord = 0;
		uint32_t TextIncluded = 1;
		uint32_t IgnoreAuthor = 0;
		std::string Text;
	};

	struct FBookContents
	{
		int32_t PageLimit = 0;
		int32_t ListPageLimit = 0;
		int32_t CharactersPerPage = 0;
		int32_t WirePageCount = 0;
		std::vector<FBookPage> Pages;
		std::string Inscription;
		uint32_t ScribeId = 0;
		std::string ScribeName;
	};

	struct FBookPageMutation
	{
		int32_t PageIndex = 0;
		uint32_t Result = 0;
	};

	struct FBookPageResponse
	{
		int32_t PageIndex = 0;
		FBookPage Page;
	};

	struct FBookEvent
	{
		FGameEventEnvelope Envelope;
		uint32_t BookId = 0;
		std::variant<std::monostate, FBookContents, FBookPageMutation, FBookPageResponse> Payload;
	};

	bool DecodeBookEvent(const uint8_t* Message, size_t Size, FBookEvent& OutEvent);
}
