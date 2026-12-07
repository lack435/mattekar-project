#include "AcCore/AcFellowshipXpShare.h"

#include "AcCore/AcSocialMessages.h"

#include <algorithm>

namespace AcCore
{
	std::vector<FFellowshipXpShare> ComputeFellowshipXpShares(
		const FFellowshipFullUpdate& Fellowship, const std::vector<uint64_t>& Experience)
	{
		if (!Fellowship.ShareExperience || Fellowship.EvenExperienceSplit || Experience.size() < 2)
		{
			return {};
		}
		std::vector<FFellowshipXpShare> Shares;
		Shares.reserve(Fellowship.Members.size());
		uint32_t TotalWeight = 0;
		for (const FFellowshipMember& Member : Fellowship.Members)
		{
			if (!Member.Level)
			{
				return {};
			}
			const size_t Level = std::min<size_t>(Member.Level, Experience.size() - 1);
			const size_t NextLevel = std::min(Level + 1, Experience.size() - 1);
			const uint32_t Weight = static_cast<uint32_t>(Experience[NextLevel] - Experience[Level]);
			Shares.push_back({Weight, 0});
			TotalWeight += Weight;
		}
		if (!TotalWeight)
		{
			return {};
		}
		for (FFellowshipXpShare& Share : Shares)
		{
			Share.TotalWeight = TotalWeight;
		}
		return Shares;
	}
}
