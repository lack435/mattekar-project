#include "AcSpellIconArt.h"

#include "Engine/Texture2D.h"

uint32 AcSpellIconArt::BubbleDid(int32 ScarabLevel)
{
	// Retail's GetByEnum(level, 0x10000006) through the DID mapper 0x2500000A (#2334). Levels 7 and 9
	// reuse level 3's bubble in retail's own table.
	switch (ScarabLevel)
	{
	case 1: return 0x060013F4u;
	case 2: return 0x060013F5u;
	case 3: return 0x060013F6u;
	case 4: return 0x060013F7u;
	case 5: return 0x060013F8u;
	case 6: return 0x060013F9u;
	case 7: return 0x060013F6u;
	case 8: return 0x06001F63u;
	case 9: return 0x060013F6u;
	case 10: return 0x060067A6u;
	default: return 0u;
	}
}

uint32 AcSpellIconArt::MarkDid(uint32 Bitfield)
{
	// The DID mapper 0x2500000B (#2334): the fellowship mark wins over the self-targeted one.
	if ((Bitfield & FellowshipBit) != 0u)
	{
		return 0x060030D7u;
	}
	if ((Bitfield & SelfTargetedBit) != 0u)
	{
		return 0x060013F3u;
	}
	return 0u;
}

bool AcSpellIconArt::IsReversed(uint32 Bitfield)
{
	return (Bitfield & ReversedBit) != 0u;
}

FAcUiItemArt AcSpellIconArt::SpellArt(uint32 IconDid, int32 ScarabLevel, uint32 Bitfield,
	FResolveIcon ResolveIcon, FResolveChrome ResolveChrome)
{
	FAcUiItemArt Art;
	if (IconDid == 0u)
	{
		return Art;
	}
	Art.Base = ResolveIcon(IconDid, IsReversed(Bitfield));
	if (Art.Base == nullptr)
	{
		return Art;
	}
	if (const uint32 Bubble = BubbleDid(ScarabLevel))
	{
		Art.Backdrop = ResolveChrome(Bubble);
	}
	if (const uint32 Mark = MarkDid(Bitfield))
	{
		Art.Overlay = ResolveChrome(Mark);
	}
	return Art;
}
