#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	struct FDatChatPose
	{
		std::string LocalText;
		std::string BroadcastText;
	};

	class FDatChatPoseTable final
	{
	public:
		static constexpr uint32_t FileId = 0x0E000007u;

		AC_CORE_API bool Decode(const uint8_t* Data, size_t Size);
		AC_CORE_API const FDatChatPose* Find(std::string_view Alias, std::string_view& OutMotionName) const;
		/** Every alias a chat line can use (its motion has a pose), lower-cased, in alphabetical order (#5971). */
		AC_CORE_API std::vector<std::string> UsableAliases() const;

	private:
		std::map<std::string, std::string> Aliases;
		std::map<std::string, FDatChatPose> Poses;
	};
}
