#include "AcCore/AcInboundMessages.h"
#include "AcCore/AcTurbineChat.h"

#include <cassert>
#include <initializer_list>

using AcCore::DecodeTurbineChatBlob;
using AcCore::DecodeTurbineChatRoomBroadcast;
using AcCore::DecodeTurbineChatSendReceipt;
using AcCore::EncodeTurbineChatBlob;
using AcCore::EncodeTurbineChatRoomSend;
using AcCore::FTurbineChatBlob;
using AcCore::FTurbineChatRoomBroadcast;
using AcCore::FTurbineChatSendReceipt;

static std::vector<uint8_t> Words(std::initializer_list<uint32_t> Values)
{
	std::vector<uint8_t> Bytes;
	for (const uint32_t Value : Values)
	{
		for (uint32_t Shift = 0; Shift < 32; Shift += 8)
		{
			Bytes.push_back(static_cast<uint8_t>(Value >> Shift));
		}
	}
	return Bytes;
}

static void TestEnvelope()
{
	std::vector<uint8_t> Message{0xDE, 0xF7, 0, 0, 11, 0, 0, 0, 0xA5, 0, 0xFF};
	const FTurbineChatBlob Blob{{0xA5, 0, 0xFF}};
	std::vector<uint8_t> Outbound = Message;
	Outbound[4] = 3;
	assert(EncodeTurbineChatBlob(Blob) == Outbound);

	FTurbineChatBlob Decoded;
	for (size_t Length = 0; Length < Message.size(); ++Length)
	{
		Decoded = Blob;
		assert(!DecodeTurbineChatBlob(Message.data(), Length, Decoded));
		assert(Decoded.Payload.empty());
	}
	Message.push_back(0xAB);
	assert(DecodeTurbineChatBlob(Message.data(), Message.size(), Decoded));
	assert(Decoded.Payload == Blob.Payload);
	std::vector<uint8_t> LongTail = Message;
	LongTail.resize(LongTail.size() + 11);
	assert(DecodeTurbineChatBlob(LongTail.data(), LongTail.size(), Decoded));
	assert(Decoded.Payload == Blob.Payload);
	Message[4] = 13;
	assert(!DecodeTurbineChatBlob(Message.data(), Message.size(), Decoded));
	assert(Decoded.Payload.empty());
	Message[4] = 11;
	Message[0] = 0xDF;
	Decoded = Blob;
	assert(!DecodeTurbineChatBlob(Message.data(), Message.size(), Decoded));
	assert(Decoded.Payload.empty());

	assert(EncodeTurbineChatBlob({}) == Words({0xF7DE, 0}));
	const std::vector<uint8_t> Empty = Words({0xF7DE, 8});
	assert(DecodeTurbineChatBlob(Empty.data(), Empty.size(), Decoded));
	assert(Decoded.Payload.empty());
}

static void TestRoomBroadcast()
{
	std::vector<uint8_t> Message = Words({0xF7DE, 59, 1, 1, 1, 0x123456, 1, 0x654321, 0, 27, 3});
	Message.insert(Message.end(), {1, 'N', 0, 2, 0xA9, 3, 0, 0, 3, 0, 0, 0, 0xAB, 0, 0xFF});
	FTurbineChatRoomBroadcast Broadcast{};
	assert(DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	assert(Broadcast.WireHeaderWords == (std::array<uint32_t, 6>{1, 1, 0x123456, 1, 0x654321, 0}));
	assert(Broadcast.RoomId == 3 && Broadcast.SenderName == u"N");
	assert(Broadcast.Text == std::u16string(u"\u03A9\0", 2));
	assert(Broadcast.SenderMetadata == (std::vector<uint8_t>{0xAB, 0, 0xFF}));
	const FTurbineChatRoomBroadcast Valid = Broadcast;
	for (size_t Length = 0; Length < Message.size(); ++Length)
	{
		Broadcast = Valid;
		assert(!DecodeTurbineChatRoomBroadcast(Message.data(), Length, Broadcast));
		assert(Broadcast.RoomId == 0 && Broadcast.Text.empty() && Broadcast.SenderMetadata.empty());
	}
	Message.push_back(0x77);
	assert(DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	Message[36] = 26; // The last metadata byte lies outside the declared body.
	assert(!DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	assert(Broadcast.RoomId == 0 && Broadcast.SenderMetadata.empty());
	Message[36] = 27;
	Message[12] = 2;
	assert(!DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	Message[12] = 1;
	Message[8] = 5;
	assert(!DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
}

static void TestSendReceipt()
{
	std::vector<uint8_t> Message = Words({0xF7DE, 56, 5, 1, 1, 0xB00B5, 1, 0xB00B5, 0, 24, 7, 2, 2, 0});
	FTurbineChatSendReceipt Receipt{};
	assert(DecodeTurbineChatSendReceipt(Message.data(), Message.size(), Receipt));
	assert(Receipt.RequestId == 7 && Receipt.Result == 0);

	Message[55] = 0x80;
	assert(DecodeTurbineChatSendReceipt(Message.data(), Message.size(), Receipt));
	assert(Receipt.RequestId == 7 && Receipt.Result < 0);
	assert(!DecodeTurbineChatSendReceipt(Message.data(), Message.size() - 1, Receipt));
	assert(Receipt.RequestId == 0 && Receipt.Result == 0);

	Message[36] = 23;
	assert(!DecodeTurbineChatSendReceipt(Message.data(), Message.size(), Receipt));
	Message[36] = 24;
	Message[48] = 1;
	assert(!DecodeTurbineChatSendReceipt(Message.data(), Message.size(), Receipt));
}

/** GDLE's size words count only the bytes after them, and its receipt has subtype 2. */
static void TestPayloadOnlySizes()
{
	std::vector<uint8_t> Message = Words({0xF7DE, 52, 1, 1, 1, 0xB0045, 1, 0xB0045, 0, 20, 3});
	Message.insert(Message.end(), {1, 'N', 0, 1, 'h', 0, 6, 0, 0, 0, 1, 2, 3, 4, 5, 6});
	FTurbineChatRoomBroadcast Broadcast{};
	assert(DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	assert(Broadcast.RoomId == 3 && Broadcast.SenderName == u"N" && Broadcast.Text == u"h");
	assert(Broadcast.SenderMetadata == (std::vector<uint8_t>{1, 2, 3, 4, 5, 6}));
	for (size_t Length = 0; Length < Message.size(); ++Length)
	{
		assert(!DecodeTurbineChatRoomBroadcast(Message.data(), Length, Broadcast));
	}

	const std::vector<uint8_t> ReceiptMessage =
		Words({0xF7DE, 48, 5, 2, 1, 0xB0045, 1, 0xB0045, 0, 16, 7, 2, 2, 0});
	FTurbineChatSendReceipt Receipt{};
	assert(DecodeTurbineChatSendReceipt(ReceiptMessage.data(), ReceiptMessage.size(), Receipt));
	assert(Receipt.RequestId == 7 && Receipt.Result == 0);
}

static void TestRoomSend()
{
	const std::vector<uint8_t> Metadata{0xAB, 0, 0xFF};
	std::vector<uint8_t> Expected = Words({0xF7DE, 60, 3, 2, 1, 0, 0, 0, 0, 28, 7, 2, 2, 3});
	Expected.insert(Expected.end(), {2, 'h', 0, 0xA9, 3, 3, 0, 0, 0, 0xAB, 0, 0xFF});
	assert(EncodeTurbineChatRoomSend(7, 3, u"h\u03A9", Metadata) == Expected);
	assert(EncodeTurbineChatRoomSend(7, 3, std::u16string_view(u"h\u03A9\0q", 4), Metadata) == Expected);

	const std::vector<uint8_t> TwoByte = EncodeTurbineChatRoomSend(7, 3, std::u16string(128, u'x'), {});
	assert(TwoByte.size() == 318 && TwoByte[56] == 0x80 && TwoByte[57] == 0x80);
	const std::vector<uint8_t> FourByte = EncodeTurbineChatRoomSend(7, 3, std::u16string(0x4000, u'x'), {});
	assert(FourByte.size() == 32832 &&
		FourByte[56] == 0xC0 && FourByte[57] == 0 && FourByte[58] == 0 && FourByte[59] == 0x40);
}

static void TestExtendedBroadcastText()
{
	constexpr uint32_t SenderLength = 128;
	constexpr uint32_t TextLength = 0x4000;
	constexpr uint32_t BodySize = 4 + 2 + SenderLength * 2 + 4 + TextLength * 2 + 4;
	std::vector<uint8_t> Message = Words({0xF7DE, 40 + BodySize, 1, 1, 1, 0, 0, 0, 0, 8 + BodySize, 3});
	Message.insert(Message.end(), {0x80, 0x80});
	for (uint32_t Index = 0; Index < SenderLength; ++Index)
	{
		Message.insert(Message.end(), {'N', 0});
	}
	Message.insert(Message.end(), {0xC0, 0, 0x00, 0x40});
	for (uint32_t Index = 0; Index < TextLength; ++Index)
	{
		Message.insert(Message.end(), {'x', 0});
	}
	Message.insert(Message.end(), {0, 0, 0, 0});

	FTurbineChatRoomBroadcast Broadcast{};
	assert(DecodeTurbineChatRoomBroadcast(Message.data(), Message.size(), Broadcast));
	assert(Broadcast.SenderName == std::u16string(SenderLength, u'N'));
	assert(Broadcast.Text == std::u16string(TextLength, u'x'));
}

int main()
{
	TestEnvelope();
	TestRoomBroadcast();
	TestSendReceipt();
	TestPayloadOnlySizes();
	TestRoomSend();
	TestExtendedBroadcastText();

	// First-light counts the shared inbound dispatcher's results.
	for (const std::vector<uint8_t>& Message : {
		Words({0xF7DE, 8}),
		Words({0xF7B0, 1, 2, 0x01F4, 0, 0, 0, 0, 0})})
	{
		AcCore::FInboundMessage Inbound{};
		assert(AcCore::DecodeInboundMessage(Message.data(), Message.size(), Inbound) ==
			AcCore::EInboundDecode::Decoded);
		assert(AcCore::DecodeInboundMessage(Message.data(), Message.size() - 1, Inbound) ==
			AcCore::EInboundDecode::Malformed);
	}
}
