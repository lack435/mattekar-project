#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcLoginMessages.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace AcCore
{
	/**
	 * The clicks a Decal filter posts to retail's character select (#5956): ThwargFilter picks the character a
	 * launcher named by clicking its row, then Enter. Retail pins character select to 800x600; its list splits
	 * one band of rows evenly over the account's character slots, in name order, and Enter sits beside it
	 * (re/wire/native-decal-actions.md "Character select clicks").
	 */
	class FCharacterSelectClicks final
	{
	public:
		/** The list a CharacterList message shows: its characters by name, over its slot count. */
		AC_CORE_API void SetRoster(const FCharacterList& List);
		/** No list: the character list is gone (entering the world, or logged off). */
		AC_CORE_API void Reset();
		/** A left-button release at (X, Y): a row selects its character; Enter gives the selected one, once. */
		AC_CORE_API std::optional<uint32_t> Release(int32_t X, int32_t Y);

		uint32_t GetSelected() const { return Selected; }

	private:
		std::vector<uint32_t> Rows; // Character IDs, in the list's name order.
		uint32_t Slots = 0;
		uint32_t Selected = 0;
	};
}
