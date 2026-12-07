#include "AcCore/AcAccountNotices.h"

#include "AcCore/AcByteReader.h"
#include "AcPackedText.h"

#include <utility>

namespace AcCore
{
	bool DecodeAccountNotice(const uint8_t* Data, size_t Size, FAccountNotice& OutNotice)
	{
		OutNotice = {};
		FByteReader Reader(Data, Size);
		uint32_t Type = 0;
		if (!Reader.ReadU32(Type))
		{
			return false;
		}
		FAccountNotice Notice;
		Notice.Type = static_cast<EAccountNoticeType>(Type);
		bool bDecoded = false;
		switch (Notice.Type)
		{
		case EAccountNoticeType::AccountBooted:
			bDecoded = ReadPackedText(Reader, Notice.Reason);
			break;
		case EAccountNoticeType::AccountBanned:
			bDecoded = Reader.ReadI32(Notice.BanSeconds) && ReadPackedText(Reader, Notice.Reason);
			break;
		case EAccountNoticeType::AwaitingSubscriptionExpiration:
			bDecoded = Reader.ReadU32(Notice.SubscriptionSeconds);
			break;
		default:
			return false;
		}
		if (!bDecoded)
		{
			return false;
		}
		OutNotice = std::move(Notice);
		return true;
	}
}
