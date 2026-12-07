#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcGameEnvelopes.h"

#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	enum class EBookActionType : uint32_t
	{
		Contents = 0x00AA,
		ModifyPage = 0x00AB,
		AddPage = 0x00AC,
		DeletePage = 0x00AD,
		PageData = 0x00AE,
	};

	struct FBookAction
	{
		FGameActionEnvelope Envelope;
		uint32_t BookId = 0;
		int32_t Page = 0;
		std::string Text;
	};

	bool DecodeBookAction(const uint8_t* Message, size_t Size, FBookAction& Out);
	AC_CORE_API std::vector<uint8_t> EncodeBookAction(uint32_t Sequence, EBookActionType Type,
		uint32_t BookId, int32_t Page = 0, std::string_view Text = {});
}
