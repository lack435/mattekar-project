#include "AcCore/AcBookActions.h"

#include "AcPackedText.h"

#include <utility>

namespace AcCore
{
	static constexpr size_t BookActionHeaderSize = 12;

	static bool HasPageIndex(EBookActionType Type)
	{
		return Type == EBookActionType::ModifyPage || Type == EBookActionType::DeletePage ||
			Type == EBookActionType::PageData;
	}

	bool DecodeBookAction(const uint8_t* Message, size_t Size, FBookAction& Out)
	{
		Out = {};
		FBookAction Action{};
		if (!DecodeGameActionEnvelope(Message, Size, Action.Envelope))
		{
			return false;
		}
		const auto Type = static_cast<EBookActionType>(Action.Envelope.ActionType);
		const bool bHasPage = HasPageIndex(Type);
		if (!bHasPage && Type != EBookActionType::Contents && Type != EBookActionType::AddPage)
		{
			return false;
		}
		FByteReader Reader(Message + BookActionHeaderSize, Size - BookActionHeaderSize);
		if (!Reader.ReadU32(Action.BookId) || (bHasPage && !Reader.ReadI32(Action.Page)) ||
			(Type == EBookActionType::ModifyPage && !ReadPackedText(Reader, Action.Text)))
		{
			return false;
		}
		Out = std::move(Action);
		return true;
	}

	std::vector<uint8_t> EncodeBookAction(uint32_t Sequence, EBookActionType Type,
		uint32_t BookId, int32_t Page, std::string_view Text)
	{
		const bool bHasPage = HasPageIndex(Type);
		if (!bHasPage && Type != EBookActionType::Contents && Type != EBookActionType::AddPage)
		{
			return {};
		}
		std::vector<uint8_t> Message;
		AppendPackedValue(Message, GameActionMessageType);
		AppendPackedValue(Message, Sequence);
		AppendPackedValue(Message, static_cast<uint32_t>(Type));
		AppendPackedValue(Message, BookId);
		if (bHasPage)
		{
			AppendPackedValue(Message, Page);
		}
		if (Type == EBookActionType::ModifyPage && !AppendPackedText(Message, Text))
		{
			return {};
		}
		return Message;
	}
}
