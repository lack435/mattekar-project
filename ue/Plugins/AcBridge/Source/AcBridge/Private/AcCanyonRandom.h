#pragma once

#include "CoreTypes.h"
#include <random>

/** Single-word integer seed and 53-bit uniform draws matching the Python art recipe. */
class FAcCanyonRandom final
{
public:
	explicit FAcCanyonRandom(uint32 Seed)
	{
		FSeedSequence Sequence{Seed};
		Engine.seed(Sequence);
	}
	double Uniform(double Minimum, double Maximum)
	{
		const uint32 High = Engine() >> 5;
		const uint32 Low = Engine() >> 6;
		return Minimum + (Maximum - Minimum) * ((High * 67108864.0 + Low) / 9007199254740992.0);
	}

private:
	struct FSeedSequence
	{
		using result_type = uint32;
		uint32 Seed = 0;
		template <typename IteratorType>
		void generate(IteratorType First, IteratorType Last) const
		{
			const int32 Count = static_cast<int32>(Last - First);
			First[0] = 19650218u;
			for (int32 Index = 1; Index < Count; ++Index)
			{
				const uint32 Previous = First[Index - 1];
				First[Index] = 1812433253u * (Previous ^ (Previous >> 30)) + Index;
			}
			int32 Index = 1;
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				for (int32 Step = 0; Step < Count - Pass; ++Step)
				{
					const uint32 Previous = First[Index - 1];
					const uint32 Mixed = Previous ^ (Previous >> 30);
					First[Index] = Pass == 0 ? (First[Index] ^ (Mixed * 1664525u)) + Seed
						: (First[Index] ^ (Mixed * 1566083941u)) - Index;
					if (++Index == Count)
					{
						First[0] = First[Count - 1];
						Index = 1;
					}
				}
			}
			First[0] = 0x80000000u;
		}
	};
	std::mt19937 Engine;
};
