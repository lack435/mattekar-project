#include "AcCore/AcAccountNotices.h"
#include "AcCore/AcInboundMessages.h"

#include <cassert>
#include <initializer_list>
#include <vector>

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

static void CheckNotice(const std::vector<uint8_t>& Bytes, AcCore::EAccountNoticeType Type,
	int32_t BanSeconds, uint32_t SubscriptionSeconds, const char* Reason)
{
	AcCore::FAccountNotice Notice;
	assert(AcCore::DecodeAccountNotice(Bytes.data(), Bytes.size(), Notice));
	assert(Notice.Type == Type && Notice.BanSeconds == BanSeconds &&
		Notice.SubscriptionSeconds == SubscriptionSeconds && Notice.Reason == Reason);
	AcCore::FInboundMessage Inbound;
	assert(AcCore::DecodeInboundMessage(Bytes.data(), Bytes.size(), Inbound) == AcCore::EInboundDecode::Decoded);
	assert(std::get<AcCore::FAccountNotice>(Inbound.Payload).Type == Type);
	for (size_t Size = 0; Size < Bytes.size(); ++Size)
	{
		assert(!AcCore::DecodeAccountNotice(Bytes.data(), Size, Notice));
		assert(Notice.Type == AcCore::EAccountNoticeType::None && Notice.Reason.empty() &&
			Notice.BanSeconds == 0 && Notice.SubscriptionSeconds == 0);
		assert(AcCore::DecodeInboundMessage(Bytes.data(), Size, Inbound) != AcCore::EInboundDecode::Decoded);
	}
	std::vector<uint8_t> Extra = Bytes;
	Extra.push_back(0xAA);
	assert(AcCore::DecodeAccountNotice(Extra.data(), Extra.size(), Notice) && Notice.Type == Type);
}

int main()
{
	using Type = AcCore::EAccountNoticeType;
	CheckNotice(Words({0xF7DC, 0x21250002}), Type::AccountBooted, 0, 0, "%!");
	CheckNotice(Words({0xF7DC, 0}), Type::AccountBooted, 0, 0, "");
	CheckNotice(Words({0xF7C1, 120, 0x4F4E0002}), Type::AccountBanned, 120, 0, "NO");
	CheckNotice(Words({0xF7C1, 0, 0}), Type::AccountBanned, 0, 0, "");
	CheckNotice(Words({0xF7C1, 0xFFFFFFFF, 0}), Type::AccountBanned, -1, 0, "");
	CheckNotice(Words({0xF651, 0xFFFFFFFF}), Type::AwaitingSubscriptionExpiration, 0, 0xFFFFFFFF, "");
	AcCore::FAccountNotice Notice;
	const std::vector<uint8_t> Wrong = Words({0x1234, 0});
	assert(!AcCore::DecodeAccountNotice(Wrong.data(), Wrong.size(), Notice));
}
