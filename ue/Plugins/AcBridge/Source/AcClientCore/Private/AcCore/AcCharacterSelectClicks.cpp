#include "AcCore/AcCharacterSelectClicks.h"

#include <algorithm>
#include <string>
#include <utility>

namespace AcCore
{
	// Retail's 800x600 character select: the list's row band, the column a row is clicked in, and Enter.
	static constexpr int32_t ListTop = 209;
	static constexpr int32_t ListBottom = 532;
	static constexpr int32_t ListLeft = 21;
	static constexpr int32_t ListRight = 221;
	static constexpr int32_t EnterLeft = 318;
	static constexpr int32_t EnterRight = 378;
	static constexpr int32_t EnterTop = 377;
	static constexpr int32_t EnterBottom = 401;

	void FCharacterSelectClicks::SetRoster(const FCharacterList& List)
	{
		std::vector<std::pair<std::string, uint32_t>> Named;
		Named.reserve(List.ActiveCharacters.size());
		for (const FCharacterIdentity& Character : List.ActiveCharacters)
		{
			Named.emplace_back(Character.Name, Character.CharacterId);
		}
		// Byte order: the list's names are ASCII, where it is the ordinal order the filter sorts by.
		std::stable_sort(Named.begin(), Named.end(), [](const auto& Left, const auto& Right)
		{
			return Left.first < Right.first;
		});
		Rows.clear();
		for (const auto& Entry : Named)
		{
			Rows.push_back(Entry.second);
		}
		// The slot count is a signed word whose -1 means no limit: no row band can be laid out from it.
		const int32_t WireSlots = static_cast<int32_t>(List.WireAllowedCharacters);
		Slots = WireSlots > 0 ? static_cast<uint32_t>(WireSlots) : 0u;
		Selected = 0;
	}

	void FCharacterSelectClicks::Reset()
	{
		Rows.clear();
		Slots = 0;
		Selected = 0;
	}

	std::optional<uint32_t> FCharacterSelectClicks::Release(int32_t X, int32_t Y)
	{
		if (Rows.empty() || !Slots)
		{
			return std::nullopt;
		}
		if (X >= ListLeft && X < ListRight && Y >= ListTop && Y < ListBottom)
		{
			const double RowHeight = static_cast<double>(ListBottom - ListTop) / Slots;
			const size_t Row = static_cast<size_t>((Y - ListTop) / RowHeight);
			// A click on an empty slot clears the selection, as it selects nothing in retail's list.
			Selected = Row < Rows.size() ? Rows[Row] : 0u;
			return std::nullopt;
		}
		if (X >= EnterLeft && X < EnterRight && Y >= EnterTop && Y < EnterBottom && Selected)
		{
			return std::exchange(Selected, 0u);
		}
		return std::nullopt;
	}
}
