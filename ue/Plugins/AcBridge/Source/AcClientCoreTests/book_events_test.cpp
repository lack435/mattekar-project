#include "AcCore/AcBookEvents.h"
#include "AcCore/AcShadowState.h"

#include <cassert>
#include <initializer_list>
#include <string_view>

using AcCore::DecodeBookEvent;
using AcCore::EBookEventType;
using AcCore::EInboundDecode;
using AcCore::FBookContents;
using AcCore::FBookEvent;
using AcCore::FBookPage;
using AcCore::FBookPageMutation;
using AcCore::FBookPageResponse;
using AcCore::FInboundMessage;
using AcCore::FShadowState;

static void AppendWords(std::vector<uint8_t>& Bytes, std::initializer_list<uint32_t> Words)
{
	for (const uint32_t Word : Words)
	{
		for (unsigned Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Word >> Shift));
		}
	}
}

static void AppendText(std::vector<uint8_t>& Bytes, std::string_view Text, bool bLongLength = false)
{
	const uint16_t Length = bLongLength ? 0xFFFFu : static_cast<uint16_t>(Text.size());
	Bytes.push_back(static_cast<uint8_t>(Length));
	Bytes.push_back(static_cast<uint8_t>(Length >> 8u));
	if (bLongLength)
	{
		AppendWords(Bytes, {static_cast<uint32_t>(Text.size())});
	}
	Bytes.insert(Bytes.end(), Text.begin(), Text.end());
	while (Bytes.size() % 4 != 0)
	{
		Bytes.push_back(0xCCu);
	}
}

static std::vector<uint8_t> BookMessage(uint32_t Type)
{
	std::vector<uint8_t> Bytes;
	AppendWords(Bytes, {0xF7B0u, 0x50000001u, 19u, Type, 0x80000003u});
	return Bytes;
}

static void CheckReset(const FBookEvent& Event)
{
	assert(Event.Envelope.EventType == 0 && Event.Envelope.ObjectId == 0 && Event.Envelope.Sequence == 0);
	assert(Event.BookId == 0 && std::holds_alternative<std::monostate>(Event.Payload));
}

static FBookEvent CheckMessage(std::vector<uint8_t> Bytes, EBookEventType Type)
{
	FBookEvent Event{};
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(DecodeBookEvent(Bytes.data(), Bytes.size(), Event));
		assert(!DecodeBookEvent(Bytes.data(), Size, Event));
		CheckReset(Event);
	}
	Bytes.push_back(0xEFu);
	assert(DecodeBookEvent(Bytes.data(), Bytes.size(), Event));
	assert(Event.Envelope.EventType == static_cast<uint32_t>(Type));
	assert(Event.Envelope.ObjectId == 0x50000001u && Event.Envelope.Sequence == 19u);
	assert(Event.BookId == 0x80000003u);
	return Event;
}

static void TestContents()
{
	std::vector<uint8_t> Bytes = BookMessage(0xB4u);
	AppendWords(Bytes, {20u, 17u, 250u, 2u, 0x50000002u});
	AppendText(Bytes, std::string_view("Lena\0", 5));
	AppendText(Bytes, "account");
	AppendWords(Bytes, {0xFFFF0002u, 0u, 4u, 0x50000003u});
	AppendText(Bytes, "");
	AppendText(Bytes, "");
	AppendWords(Bytes, {7u});
	AppendText(Bytes, std::string_view("A\0B\0", 4), true);
	AppendText(Bytes, "Title");
	AppendWords(Bytes, {0x50000004u});
	AppendText(Bytes, "Scribe");

	const FBookEvent Event = CheckMessage(Bytes, EBookEventType::Contents);
	const FBookContents& Contents = std::get<FBookContents>(Event.Payload);
	assert(Contents.PageLimit == 20 && Contents.ListPageLimit == 17 && Contents.CharactersPerPage == 250);
	assert(Contents.WirePageCount == 2 && Contents.Pages.size() == 2);
	assert(Contents.Inscription == "Title" && Contents.ScribeId == 0x50000004u && Contents.ScribeName == "Scribe");
	const FBookPage& First = Contents.Pages[0];
	assert(First.AuthorId == 0x50000002u && First.AuthorName == "Lena" && First.AuthorAccount == "account");
	assert(First.WireFormatWord == 0xFFFF0002u && First.TextIncluded == 0 && First.IgnoreAuthor == 4);
	assert(First.Text.empty());
	const FBookPage& Second = Contents.Pages[1];
	assert(Second.AuthorId == 0x50000003u && Second.AuthorName.empty() && Second.AuthorAccount.empty());
	assert(Second.WireFormatWord == 7u && Second.TextIncluded == 7u && Second.IgnoreAuthor == 0);
	assert(Second.Text == std::string_view("A\0B", 3));
}

static void TestEmptyContents()
{
	std::vector<uint8_t> Bytes = BookMessage(0xB4u);
	AppendWords(Bytes, {10u, 10u, 100u});
	const size_t CountOffset = Bytes.size();
	AppendWords(Bytes, {UINT32_MAX});
	AppendText(Bytes, "");
	AppendWords(Bytes, {0u});
	AppendText(Bytes, "");

	FBookEvent Event = CheckMessage(Bytes, EBookEventType::Contents);
	const FBookContents& Contents = std::get<FBookContents>(Event.Payload);
	assert(Contents.WirePageCount == -1 && Contents.Pages.empty());
	assert(Contents.ScribeId == 0 && Contents.ScribeName.empty() && Contents.Inscription.empty());
	Bytes[CountOffset + 3] = 0x7Fu;
	assert(!DecodeBookEvent(Bytes.data(), Bytes.size(), Event));
	CheckReset(Event);
}

static void TestPageResponses()
{
	for (const uint32_t Tag : {0u, 0xFFFF0001u, 0xFFFF0002u})
	{
		std::vector<uint8_t> Bytes = BookMessage(0xB8u);
		AppendWords(Bytes, {1u, 0x50000005u});
		AppendText(Bytes, "New author");
		AppendText(Bytes, "");
		AppendWords(Bytes, {Tag});
		if (Tag == 0xFFFF0002u)
		{
			AppendWords(Bytes, {9u, 12u});
			AppendText(Bytes, "New text");
		}
		else if (Tag != 0)
		{
			AppendText(Bytes, "");
		}
		const FBookEvent Event = CheckMessage(Bytes, EBookEventType::PageDataResponse);
		const FBookPageResponse& Response = std::get<FBookPageResponse>(Event.Payload);
		assert(Response.PageIndex == 1 && Response.Page.AuthorId == 0x50000005u);
		assert(Response.Page.AuthorName == "New author" && Response.Page.AuthorAccount.empty());
		assert(Response.Page.WireFormatWord == Tag);
		if (Tag == 0xFFFF0002u)
		{
			assert(Response.Page.TextIncluded == 9 && Response.Page.IgnoreAuthor == 12 && Response.Page.Text == "New text");
		}
		else
		{
			assert(Response.Page.TextIncluded == (Tag == 0 ? 0u : 1u));
			assert(Response.Page.IgnoreAuthor == 0 && Response.Page.Text.empty());
		}
	}
}

static void TestShadowProjection()
{
	std::vector<uint8_t> Contents = BookMessage(0xB4u);
	AppendWords(Contents, {3u, 5u, 200u, 1u, 42u});
	AppendText(Contents, "Author");
	AppendText(Contents, "");
	AppendWords(Contents, {0u});
	AppendText(Contents, "Inscription");
	AppendWords(Contents, {42u});
	AppendText(Contents, "Scribe");

	FShadowState State{};
	FInboundMessage Message{};
	assert(State.Consume(Contents.data(), Contents.size(), Message) == EInboundDecode::Decoded);
	assert(State.GetBook() && State.GetBook()->BookId == 0x80000003u);
	assert(State.GetBookTitle() == "Inscription");
	assert(State.GetBook()->Contents.PageLimit == 3 && State.GetBook()->Contents.CharactersPerPage == 200);
	assert(State.GetBook()->Contents.Pages.size() == 1);
	assert(State.GetBook()->Contents.Pages[0].TextIncluded == 0);
	assert(State.GetBook()->OpenGeneration == 1);

	std::vector<uint8_t> Page = BookMessage(0xB8u);
	AppendWords(Page, {0u, 42u});
	AppendText(Page, "Author");
	AppendText(Page, "");
	AppendWords(Page, {1u});
	AppendText(Page, "Fetched page");
	assert(State.Consume(Page.data(), Page.size() - 1, Message) == EInboundDecode::Malformed);
	assert(State.GetBook()->Contents.Pages[0].TextIncluded == 0);

	Page[16] = 0x04u;
	assert(State.Consume(Page.data(), Page.size(), Message) == EInboundDecode::Decoded);
	assert(State.GetBook()->Contents.Pages[0].TextIncluded == 0);
	Page[16] = 0x03u;
	assert(State.Consume(Page.data(), Page.size(), Message) == EInboundDecode::Decoded);
	assert(State.GetBook()->Contents.Pages.size() == 1);
	assert(State.GetBook()->Contents.Pages[0].Text == "Fetched page");
	assert(State.GetBook()->OpenGeneration == 1);

	Page[20] = 1u;
	assert(State.Consume(Page.data(), Page.size(), Message) == EInboundDecode::Decoded);
	assert(State.GetBook()->Contents.Pages.size() == 2);
	assert(State.GetBook()->Contents.Pages[1].Text == "Fetched page");

	for (const uint32_t Type : {0xB6u, 0xB7u})
	{
		std::vector<uint8_t> Notice = BookMessage(Type);
		AppendWords(Notice, {0u, 1u});
		assert(State.Consume(Notice.data(), Notice.size(), Message) == EInboundDecode::Decoded);
		assert(State.GetBook()->Contents.Pages.size() == 2);
	}

	assert(State.Consume(Contents.data(), Contents.size(), Message) == EInboundDecode::Decoded);
	assert(State.GetBook()->Contents.Pages.size() == 1);
	assert(State.GetBook()->Contents.Pages[0].TextIncluded == 0);
	assert(State.GetBook()->OpenGeneration == 2);
	State.Reset();
	assert(!State.GetBook() && !State.GetBookTitle());
}

int main()
{
	TestContents();
	TestEmptyContents();
	TestPageResponses();
	TestShadowProjection();

	std::vector<uint8_t> Add = BookMessage(0xB6u);
	AppendWords(Add, {3u, 7u});
	FBookEvent Event = CheckMessage(Add, EBookEventType::AddPageResponse);
	assert(std::get<FBookPageMutation>(Event.Payload).PageIndex == 3);
	assert(std::get<FBookPageMutation>(Event.Payload).Result == 7u);

	std::vector<uint8_t> Delete = BookMessage(0xB7u);
	AppendWords(Delete, {UINT32_MAX, 0u});
	Event = CheckMessage(Delete, EBookEventType::DeletePageResponse);
	assert(std::get<FBookPageMutation>(Event.Payload).PageIndex == -1);
	assert(std::get<FBookPageMutation>(Event.Payload).Result == 0);

	Delete[0] = 0xB1u;
	assert(!DecodeBookEvent(Delete.data(), Delete.size(), Event));
	CheckReset(Event);
	Delete[0] = 0xB0u;
	Delete[12] = 0xB5u;
	assert(!DecodeBookEvent(Delete.data(), Delete.size(), Event));
	CheckReset(Event);
}
