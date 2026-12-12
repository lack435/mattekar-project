#pragma once

#include "Kit/AcUiItemSlot.h"
#include "Templates/Function.h"

class UMaterialInterface;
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

	/** Retail's Reversed (red) fill texture: the DID mapper 0x2500000B, key 1. */
	inline constexpr uint32 ReversedFillDid = 0x06004C3Eu;

	/**
	 * The red rim's width, a share of the icon's side (a touch wider than an item's 0.032, to read at the
	 * spell bar's size), and the effect layer's size as a multiple of the icon's, so a rim round art that
	 * reaches the icon's edge is not cut off there (#7821).
	 */
	inline constexpr float ReversedRimWidth = 0.042f;
	inline constexpr float ReversedRimScale = 1.12f;

	/** Whether the spell is Reversed (harmful): its icon shows retail's red fill, or the red rim. */
	bool IsReversed(uint32 Bitfield);

	/**
	 * Resolves a spell icon at the player's rendition, or null while it is not resident. bReversed asks for a
	 * Reversed spell's icon; bOutReversedFill says whether the texture carries retail's red fill (the Classic one).
	 */
	using FResolveIcon = TFunctionRef<UTexture2D*(uint32 IconDid, bool bReversed, bool& bOutReversedFill)>;
	/** Resolves a bubble or a mark by DID, or null while it is not resident. */
	using FResolveChrome = TFunctionRef<UTexture2D*(uint32 Did)>;
	/**
	 * Resolves the red rim drawn under an icon without the red fill (#7821), leaving out the art under Mark (the
	 * corner mark over the icon, or null), or null while it is not there.
	 */
	using FResolveRim = TFunctionRef<UMaterialInterface*(UTexture2D& Icon, UTexture2D* Mark)>;

	/**
	 * The spell's art: Backdrop the bubble, Base the icon, Overlay the mark, and for a Reversed spell whose icon
	 * has no red fill (Restored, Remastered) the red rim as the effect layer under it. Empty while the icon is
	 * not resident, so a slot never shows the bubble alone.
	 */
	FAcUiItemArt SpellArt(uint32 IconDid, int32 ScarabLevel, uint32 Bitfield,
		FResolveIcon ResolveIcon, FResolveChrome ResolveChrome, FResolveRim ResolveRim);
}
