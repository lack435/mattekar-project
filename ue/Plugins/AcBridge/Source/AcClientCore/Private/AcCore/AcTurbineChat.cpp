// Engine-free. Implements re/wire/turbine-chat.md.
#include "AcCore/AcTurbineChat.h"

#include "AcCore/AcByteReader.h"

#include <cstring>
#include <initializer_list>
#include <limits>
#include <utility>

namespace AcCore
{
	static constexpr uint32_t EnvelopeSize = 2 * sizeof(uint32_t);

	/**
	 * What a server's size words count: the bytes that follow (GDLE, as the retail writer does), or those and the
	 * eight bytes of the outer header (ACE).
	 */
	enum class ESizeWords { Payload, PayloadAndHeader };

	static bool ReadSizedBytes(FByteReader& Reader, uint32_t Length, ESizeWords Counts, const uint8_t*& OutBytes,
		uint32_t& OutLength)
	{
		const uint32_t Extra = Counts == ESizeWords::PayloadAndHeader ? EnvelopeSize : 0u;
		if (Length < Extra)
		{
			return false;
		}
		OutLength = Length - Extra;
		return Reader.ReadBytes(OutLength, OutBytes);
	}

	static bool ReadInboundEnvelope(FByteReader& Reader, const uint8_t*& OutPayload, uint32_t& OutLength,
		ESizeWords& OutCounts)
	{
		uint32_t Type = 0;
		uint32_t Length = 0;
		if (!Reader.ReadU32(Type) || Type != TurbineChatMessageType || !Reader.ReadU32(Length))
		{
			return false;
		}
		// The message ends with its payload, so a size of exactly the rest counts the payload alone.
		OutCounts = Length == Reader.GetRemaining() ? ESizeWords::Payload : ESizeWords::PayloadAndHeader;
		return ReadSizedBytes(Reader, Length, OutCounts, OutPayload, OutLength);
	}

	bool DecodeTurbineChatBlob(const uint8_t* Message, size_t Size, FTurbineChatBlob& OutBlob)
	{
		OutBlob = {};
		FByteReader Reader(Message, Size);
		uint32_t Length = 0;
		const uint8_t* Payload = nullptr;
		ESizeWords Counts{};
		if (!ReadInboundEnvelope(Reader, Payload, Length, Counts))
		{
			return false;
		}
		OutBlob.Payload.assign(Payload, Payload + Length);
		return true;
	}

	std::vector<uint8_t> EncodeTurbineChatBlob(const FTurbineChatBlob& Blob)
	{
		const size_t Size = Blob.Payload.size();
		std::vector<uint8_t> Bytes;
		if (Size > (std::numeric_limits<uint32_t>::max)() || Size > Bytes.max_size() - EnvelopeSize)
		{
			return Bytes;
		}
		const uint32_t Length = static_cast<uint32_t>(Size);
		Bytes.resize(EnvelopeSize + Size);
		std::memcpy(Bytes.data(), &TurbineChatMessageType, sizeof(uint32_t));
		std::memcpy(Bytes.data() + sizeof(uint32_t), &Length, sizeof(uint32_t));
		if (Size != 0)
		{
			std::memcpy(Bytes.data() + EnvelopeSize, Blob.Payload.data(), Size);
		}
		return Bytes;
	}

	static bool ReadRoomText(FByteReader& Reader, std::u16string& OutText)
	{
		uint8_t First = 0;
		if (!Reader.ReadU8(First))
		{
			return false;
		}
		uint32_t Length = First;
		if ((First & 0x80) != 0)
		{
			uint8_t Second = 0;
			if (!Reader.ReadU8(Second))
			{
				return false;
			}
			Length = (static_cast<uint32_t>(First & 0x7F) << 8) | Second;
			if ((First & 0x40) != 0)
			{
				uint16_t LowWord = 0;
				if (!Reader.ReadU16(LowWord))
				{
					return false;
				}
				Length = ((Length & 0x3FFF) << 16) | LowWord;
			}
		}

		if (Length > Reader.GetRemaining() / sizeof(uint16_t))
		{
			return false;
		}
		OutText.reserve(Length);
		for (uint32_t Index = 0; Index < Length; ++Index)
		{
			uint16_t Character = 0;
			if (!Reader.ReadU16(Character))
			{
				return false;
			}
			OutText.push_back(static_cast<char16_t>(Character));
		}
		return true;
	}

	static bool ReadInboundRoomBody(const uint8_t* Message, size_t Size, uint32_t ExpectedKind,
		std::array<uint32_t, 6>& OutHeaderWords, const uint8_t*& OutBody, uint32_t& OutBodySize)
	{
		FByteReader Envelope(Message, Size);
		const uint8_t* Payload = nullptr;
		uint32_t PayloadSize = 0;
		ESizeWords Counts{};
		if (!ReadInboundEnvelope(Envelope, Payload, PayloadSize, Counts))
		{
			return false;
		}

		FByteReader Header(Payload, PayloadSize);
		uint32_t Kind = 0;
		if (!Header.ReadU32(Kind) || Kind != ExpectedKind)
		{
			return false;
		}
		for (uint32_t& Word : OutHeaderWords)
		{
			if (!Header.ReadU32(Word))
			{
				return false;
			}
		}
		uint32_t DeclaredSize = 0;
		return Header.ReadU32(DeclaredSize) && ReadSizedBytes(Header, DeclaredSize, Counts, OutBody, OutBodySize);
	}

	bool DecodeTurbineChatRoomBroadcast(const uint8_t* Message, size_t Size, FTurbineChatRoomBroadcast& OutBroadcast)
	{
		OutBroadcast = {};
		FTurbineChatRoomBroadcast Broadcast{};
		const uint8_t* BodyBytes = nullptr;
		uint32_t BodySize = 0;
		if (!ReadInboundRoomBody(Message, Size, 1, Broadcast.WireHeaderWords, BodyBytes, BodySize) ||
			Broadcast.WireHeaderWords[0] != 1)
		{
			return false;
		}

		FByteReader Body(BodyBytes, BodySize);
		uint32_t MetadataSize = 0;
		const uint8_t* Metadata = nullptr;
		if (!Body.ReadU32(Broadcast.RoomId) || !ReadRoomText(Body, Broadcast.SenderName) ||
			!ReadRoomText(Body, Broadcast.Text) || !Body.ReadU32(MetadataSize) ||
			!Body.ReadBytes(MetadataSize, Metadata))
		{
			return false;
		}
		Broadcast.SenderMetadata.assign(Metadata, Metadata + MetadataSize);
		OutBroadcast = std::move(Broadcast);
		return true;
	}

	bool DecodeTurbineChatSendReceipt(const uint8_t* Message, size_t Size, FTurbineChatSendReceipt& OutReceipt)
	{
		OutReceipt = {};
		std::array<uint32_t, 6> HeaderWords{};
		const uint8_t* BodyBytes = nullptr;
		uint32_t BodySize = 0;
		if (!ReadInboundRoomBody(Message, Size, 5, HeaderWords, BodyBytes, BodySize) ||
			(HeaderWords[0] != 1 && HeaderWords[0] != 2)) // ACE, GDLE
		{
			return false;
		}

		FByteReader Body(BodyBytes, BodySize);
		FTurbineChatSendReceipt Receipt{};
		uint32_t Response = 0;
		uint32_t Method = 0;
		if (!Body.ReadU32(Receipt.RequestId) || !Body.ReadU32(Response) || !Body.ReadU32(Method) ||
			Response != 2 || Method != 2 || !Body.ReadI32(Receipt.Result))
		{
			return false;
		}
		OutReceipt = Receipt;
		return true;
	}

	static void AppendWord(std::vector<uint8_t>& OutBytes, uint32_t Value)
	{
		const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(&Value);
		OutBytes.insert(OutBytes.end(), Bytes, Bytes + sizeof(Value));
	}

	static void AppendRoomText(std::vector<uint8_t>& OutBytes, std::u16string_view Text)
	{
		const uint32_t Length = static_cast<uint32_t>(Text.size());
		if (Length <= 0x7F)
		{
			OutBytes.push_back(static_cast<uint8_t>(Length));
		}
		else if (Length <= 0x3FFF)
		{
			OutBytes.push_back(static_cast<uint8_t>(0x80 | (Length >> 8)));
			OutBytes.push_back(static_cast<uint8_t>(Length));
		}
		else
		{
			OutBytes.push_back(static_cast<uint8_t>(0xC0 | (Length >> 24)));
			OutBytes.push_back(static_cast<uint8_t>(Length >> 16));
			OutBytes.push_back(static_cast<uint8_t>(Length));
			OutBytes.push_back(static_cast<uint8_t>(Length >> 8));
		}
		if (!Text.empty())
		{
			const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Text.data());
			OutBytes.insert(OutBytes.end(), Bytes, Bytes + Text.size() * sizeof(char16_t));
		}
	}

	std::vector<uint8_t> EncodeTurbineChatRoomSend(uint32_t RequestId, uint32_t RoomId,
		std::u16string_view Text, const std::vector<uint8_t>& SenderMetadata)
	{
		Text = Text.substr(0, Text.find(u'\0'));
		if (Text.size() > 0x3FFFFFFFu || SenderMetadata.size() > (std::numeric_limits<uint32_t>::max)())
		{
			return {};
		}
		constexpr size_t ChatHeaderSize = 8 * sizeof(uint32_t);
		constexpr size_t FixedBodySize = 5 * sizeof(uint32_t);
		const unsigned CountSize = Text.size() <= 0x7F ? 1 : Text.size() <= 0x3FFF ? 2 : 4;
		const uint64_t BodySize = FixedBodySize + CountSize +
			static_cast<uint64_t>(Text.size()) * sizeof(char16_t) + SenderMetadata.size();
		FTurbineChatBlob Blob{};
		if (BodySize + ChatHeaderSize > (std::numeric_limits<uint32_t>::max)() ||
			BodySize + ChatHeaderSize > Blob.Payload.max_size())
		{
			return {};
		}
		Blob.Payload.reserve(static_cast<size_t>(BodySize + ChatHeaderSize));
		for (const uint32_t Word : {3u, 2u, 1u, 0u, 0u, 0u, 0u, static_cast<uint32_t>(BodySize),
			RequestId, 2u, 2u, RoomId})
		{
			AppendWord(Blob.Payload, Word);
		}
		AppendRoomText(Blob.Payload, Text);
		AppendWord(Blob.Payload, static_cast<uint32_t>(SenderMetadata.size()));
		Blob.Payload.insert(Blob.Payload.end(), SenderMetadata.begin(), SenderMetadata.end());
		return EncodeTurbineChatBlob(Blob);
	}
}
