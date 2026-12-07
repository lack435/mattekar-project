#include "AcCore/AcBookActions.h"

#include <cassert>
#include <initializer_list>

using AcCore::EBookActionType;

static void Check(EBookActionType Type, int32_t Page, std::string_view Text,
	std::initializer_list<uint8_t> Body)
{
	constexpr uint32_t Sequence = 0x12345678;
	constexpr uint32_t Book = 0x80000044;
	std::vector<uint8_t> Expected{0xB1, 0xF7, 0, 0, 0x78, 0x56, 0x34, 0x12,
		static_cast<uint8_t>(Type), 0, 0, 0, 0x44, 0, 0, 0x80};
	Expected.insert(Expected.end(), Body);
	const std::vector<uint8_t> Wire = AcCore::EncodeBookAction(Sequence, Type, Book, Page, Text);
	assert(Wire == Expected);
	AcCore::FBookAction Action;
	assert(AcCore::DecodeBookAction(Wire.data(), Wire.size(), Action));
	assert(Action.Envelope.Sequence == Sequence);
	assert(Action.Envelope.ActionType == static_cast<uint32_t>(Type));
	assert(Action.BookId == Book && Action.Page == Page && Action.Text == Text);
	for (size_t Prefix = 0; Prefix < Wire.size(); ++Prefix)
	{
		assert(!AcCore::DecodeBookAction(Wire.data(), Prefix, Action));
		assert(Action.Envelope.ActionType == 0 && Action.BookId == 0 && Action.Text.empty());
	}
}

int main()
{
	Check(EBookActionType::Contents, 0, "", {});
	Check(EBookActionType::AddPage, 0, "", {});
	Check(EBookActionType::PageData, 258, "", {2, 1, 0, 0});
	Check(EBookActionType::DeletePage, 1, "", {1, 0, 0, 0});
	Check(EBookActionType::ModifyPage, 2, "A\xE9\n", {2, 0, 0, 0, 3, 0, 0x41, 0xE9, 10, 0, 0, 0});
	Check(EBookActionType::ModifyPage, 0, "", {0, 0, 0, 0, 0, 0, 0, 0});
}
