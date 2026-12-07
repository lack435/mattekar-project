#pragma once

#include <cmath>
#include <cstddef>
#include <optional>

namespace AcCore
{
	struct FSkyKeyframeInterval
	{
		size_t From = 0;
		size_t To = 0;
		float Fraction = 0.0f;
	};

	// Keys are ordered by phase. Before the first key retail uses the first interval.
	template <typename PhaseAccessor>
	std::optional<FSkyKeyframeInterval> FindSkyKeyframeInterval(size_t Count, float Phase, PhaseAccessor KeyPhase)
	{
		if (!Count || !(Phase >= 0.0f && Phase < 1.0f))
		{
			return std::nullopt;
		}
		size_t Next = 1;
		while (Next < Count && KeyPhase(Next) <= Phase)
		{
			++Next;
		}
		const float Begin = KeyPhase(Next - 1);
		const float Interval = (Next == Count ? 1.0f : KeyPhase(Next)) - Begin;
		if (!(Interval > 0.0f))
		{
			return std::nullopt;
		}
		const float Fraction = (Phase - Begin) / Interval;
		if (!std::isfinite(Fraction))
		{
			return std::nullopt;
		}
		return FSkyKeyframeInterval{Next - 1, Next == Count ? 0 : Next, Fraction};
	}
}
