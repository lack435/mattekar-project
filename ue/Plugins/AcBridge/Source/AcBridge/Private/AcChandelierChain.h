#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * How far the hexagonal iron chandelier (setup 0x02000081) hangs below its ceiling plate (#4281). Short is
 * retail's: the plate 177 cm above the fixture origin. Medium and long stack sections of drop chain between
 * the ceiling eye and a raised plate, so the lengths share one source (art-lab
 * source/assets/iron-chandelier/build_drop_scene.py, export iron-chandelier-v4).
 */
enum class EAcChandelierChain : uint8
{
	Short,
	Medium,
	Long,
	ExtraLong,
	Story,
};

namespace AcChandelierChain
{
	/** One two-link section of drop chain, cm (build_drop_scene.py DROP_PITCH). The plate rises this much per section. */
	inline constexpr double SectionCm = 18.8;
	/** Top of the authored ceiling plate above the short fixture's origin. */
	inline constexpr double PlateAboveMountCm = 176.75;
	/** The underside of the ceiling plate's boss in the fixture's frame at the short drop, cm: where the ceiling
	 *  eye hangs, and so the pivot everything below it swings about. */
	inline constexpr double PivotZCm = 165.6;
	/** About where the ring's weight sits in the fixture's frame, cm: the swing's pendulum ends here. */
	inline constexpr double RingZCm = 25.0;
	/** The slot editor's ceiling drop for the short fixture: its origin sits this far below the ceiling, cm. */
	inline constexpr double ShortCeilingDropCm = 180.0;

	inline constexpr int32 Sections(EAcChandelierChain Chain)
	{
		switch (Chain)
		{
		case EAcChandelierChain::Story: return 26;
		case EAcChandelierChain::ExtraLong: return 43;
		case EAcChandelierChain::Long: return 14;
		case EAcChandelierChain::Medium: return 7;
		default: return 0;
		}
	}

	/** The ceiling drop of a chain length: the short drop plus the plate's rise, cm. */
	inline constexpr double CeilingDropCm(EAcChandelierChain Chain)
	{
		return ShortCeilingDropCm + Sections(Chain) * SectionCm;
	}

	/** The chain name stored in the slot table. */
	inline const TCHAR* Name(EAcChandelierChain Chain)
	{
		switch (Chain)
		{
		case EAcChandelierChain::Story: return TEXT("story");
		case EAcChandelierChain::ExtraLong: return TEXT("extra-long");
		case EAcChandelierChain::Long: return TEXT("long");
		case EAcChandelierChain::Medium: return TEXT("medium");
		default: return TEXT("short");
		}
	}

	inline bool Parse(const FString& Text, EAcChandelierChain& OutChain)
	{
		for (const EAcChandelierChain Chain : {EAcChandelierChain::Short, EAcChandelierChain::Medium, EAcChandelierChain::Long, EAcChandelierChain::ExtraLong})
		{
			if (Text == Name(Chain))
			{
				OutChain = Chain;
				return true;
			}
		}
		return false;
	}
}
