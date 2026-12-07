#include "AcCore/AcBookEvents.h"

#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"

#include <cstring>
#include <utility>

namespace AcCore
{
	static bool ReadBookSignedWord(FByteReader& Reader, int32_t& OutValue)
	{
		uint32_t Word = 0;
		if (!Reader.ReadU32(Word))
		{
			return false;
		}
		std::memcpy(&OutValue, &Word, sizeof(OutValue));
		return true;
	}

	static bool ReadBookPage(FByteReader& Reader, FBookPage& OutPage)
	{
		if (!Reader.ReadU32(OutPage.AuthorId) || !ReadPackedText(Reader, OutPage.AuthorName) ||
			!ReadPackedText(Reader, OutPage.AuthorAccount) || !Reader.ReadU32(OutPage.WireFormatWord))
		{
			return false;
		}
		if (OutPage.WireFormatWord == 0xFFFF0002u)
		{
			if (!Reader.ReadU32(OutPage.TextIncluded) || !Reader.ReadU32(OutPage.IgnoreAuthor))
			{
				return false;
			}
		}
		else if ((OutPage.WireFormatWord >> 16u) != 0xFFFFu)
		{
			OutPage.TextIncluded = OutPage.WireFormatWord;
		}
		return OutPage.TextIncluded == 0 || ReadPackedText(Reader, OutPage.Text);
	}

	static bool ReadBookContents(FByteReader& Reader, FBookContents& OutContents)
	{
		if (!ReadBookSignedWord(Reader, OutContents.PageLimit) ||
			!ReadBookSignedWord(Reader, OutContents.ListPageLimit) ||
			!ReadBookSignedWord(Reader, OutContents.CharactersPerPage) ||
			!ReadBookSignedWord(Reader, OutContents.WirePageCount))
		{
			return false;
		}
		// The smallest page has an id, two empty aligned strings and a legacy false word.
		constexpr size_t MinimumPageBytes = 16;
		constexpr size_t ScribeAndInscriptionMinimumBytes = 12;
		if (Reader.GetRemaining() < ScribeAndInscriptionMinimumBytes ||
			(OutContents.WirePageCount > 0 && static_cast<size_t>(OutContents.WirePageCount) >
				(Reader.GetRemaining() - ScribeAndInscriptionMinimumBytes) / MinimumPageBytes))
		{
			return false;
		}
		for (int32_t Index = 0; Index < OutContents.WirePageCount; ++Index)
		{
			if (!ReadBookPage(Reader, OutContents.Pages.emplace_back()))
			{
				return false;
			}
		}
		return ReadPackedText(Reader, OutContents.Inscription) && Reader.ReadU32(OutContents.ScribeId) &&
			ReadPackedText(Reader, OutContents.ScribeName);
	}

	static bool ReadBookEvent(FByteReader& Reader, FBookEvent& OutEvent)
	{
		switch (static_cast<EBookEventType>(OutEvent.Envelope.EventType))
		{
		case EBookEventType::Contents:
			return ReadBookContents(Reader, OutEvent.Payload.emplace<FBookContents>());
		case EBookEventType::AddPageResponse:
		case EBookEventType::DeletePageResponse:
		{
			FBookPageMutation& Mutation = OutEvent.Payload.emplace<FBookPageMutation>();
			return ReadBookSignedWord(Reader, Mutation.PageIndex) && Reader.ReadU32(Mutation.Result);
		}
		case EBookEventType::PageDataResponse:
		{
			FBookPageResponse& Response = OutEvent.Payload.emplace<FBookPageResponse>();
			return ReadBookSignedWord(Reader, Response.PageIndex) && ReadBookPage(Reader, Response.Page);
		}
		default:
			return false;
		}
	}

	bool DecodeBookEvent(const uint8_t* Message, size_t Size, FBookEvent& OutEvent)
	{
		OutEvent = {};
		FBookEvent Event{};
		if (!DecodeGameEventEnvelope(Message, Size, Event.Envelope))
		{
			return false;
		}
		constexpr size_t PayloadOffset = 16;
		FByteReader Reader(Message + PayloadOffset, Size - PayloadOffset);
		if (!Reader.ReadU32(Event.BookId) || !ReadBookEvent(Reader, Event))
		{
			return false;
		}
		OutEvent = std::move(Event);
		return true;
	}
}
