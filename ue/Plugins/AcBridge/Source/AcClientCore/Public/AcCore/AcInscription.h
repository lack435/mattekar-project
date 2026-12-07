#pragma once

#include "AcCore/AcCoreApi.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace AcCore
{
	class FShadowState;
	struct FAppraisalProfile;

	/** Only the facts needed to authorize a write; text remains in the retail narrow code page. */
	struct FInscriptionAppraisal
	{
		uint32_t ItemId = 0;
		uint32_t PlayerId = 0;
		uint32_t Generation = 0;
		uint16_t Instance = 0;
		bool bSuccessful = false;
		bool bTruncated = false;
		bool bInscribable = false;
		bool bScribeIsPlayer = false;
		std::string Text;
		std::string ScribeName;
	};

	enum class EInscriptionRefusal : uint8_t
	{
		None,
		Stale,
		BadText,
		NoItem,
		NotOwned,
		NotInscribable,
		OtherScribe,
		Unchanged
	};

	AC_CORE_API FInscriptionAppraisal MakeInscriptionAppraisal(const FShadowState& World,
		const FAppraisalProfile& Profile, uint32_t ItemId, uint32_t Generation);
	AC_CORE_API EInscriptionRefusal CheckInscriptionRequest(const FShadowState& World,
		const FInscriptionAppraisal& Appraisal, uint32_t PlayerId, uint32_t Generation, std::string_view Text);
	AC_CORE_API bool IsInscriptionScribe(const FShadowState& World, std::string_view Name);
	AC_CORE_API std::vector<uint8_t> EncodeInscriptionAction(uint32_t Sequence, uint32_t ItemId,
		std::string_view Text);
}
