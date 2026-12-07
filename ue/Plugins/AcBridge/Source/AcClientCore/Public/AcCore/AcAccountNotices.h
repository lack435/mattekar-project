#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace AcCore
{
	// Engine-free. See re/wire/account-notices.md.
	enum class EAccountNoticeType : uint32_t
	{
		None = 0,
		AwaitingSubscriptionExpiration = 0xF651,
		AccountBanned = 0xF7C1,
		AccountBooted = 0xF7DC,
	};

	struct FAccountNotice
	{
		EAccountNoticeType Type = EAccountNoticeType::None;
		std::string Reason;
		int32_t BanSeconds = 0;
		uint32_t SubscriptionSeconds = 0;
	};

	AC_CORE_API bool DecodeAccountNotice(const uint8_t* Data, size_t Size, FAccountNotice& OutNotice);
}
