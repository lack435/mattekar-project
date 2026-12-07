#pragma once

#include "Kit/AcUiItemSlot.h"
#include "Templates/Function.h"

class UTexture2D;

/**
 * A spell's icon composed as retail's ClientMagicSystem::CompositeSpellIcon composes it (#2334;
 * re/offsets/action-bar.md "Retail icon composition"): the level bubble keyed on the scarab level,
 * the icon with its white filled (the Reversed fill for a Reversed spell), and the corner mark.
 * Stateless: the caller resolves each texture, so the spell bar, the spellbook, the Effects rows and a
 * spell drag compose one way.
 */
namespace AcSpellIconArt
{
	/** CSpellBase bitfield bits the composition reads. */
	inline constexpr uint32 SelfTargetedBit = 0x0008u;
	inline constexpr uint32 ReversedBit = 0x0010u;
	inline constexpr uint32 FellowshipBit = 0x2000u;

	/** Retail's level bubble for a scarab level (1-10); 0 (no bubble) outside it. */
	uint32 BubbleDid(int32 ScarabLevel);

	/** Retail's corner mark: the fellowship mark, else the self-targeted one, else 0 (none). */
	uint32 MarkDid(uint32 Bitfield);

	/** Whether the spell shows the icon's Reversed (red) fill, the spell corpus's variant 1. */
	bool IsReversed(uint32 Bitfield);

	/** Resolves a spell icon (bReversed: its Reversed fill) or null while it is not resident. */
	using FResolveIcon = TFunctionRef<UTexture2D*(uint32 IconDid, bool bReversed)>;
	/** Resolves a bubble or a mark by DID, or null while it is not resident. */
	using FResolveChrome = TFunctionRef<UTexture2D*(uint32 Did)>;

	/**
	 * The spell's art: Backdrop the bubble, Base the icon, Overlay the mark. Empty while the icon is
	 * not resident, so a slot never shows the bubble alone.
	 */
	FAcUiItemArt SpellArt(uint32 IconDid, int32 ScarabLevel, uint32 Bitfield,
		FResolveIcon ResolveIcon, FResolveChrome ResolveChrome);
}
