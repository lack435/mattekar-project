#pragma once

#include "AcCore/AcCoreApi.h"
#include "AcCore/AcUiArt.h"
#include <cstdint>
#include <functional>

// The 32 x 32 icon retail shows for an item in its windows, composed from the item's icon
// layers and its type and effect art (re/wire/ui-items.md).
namespace AcCore
{
	// What the client knows of an item that its icon depends on (the item's public description).
	struct FUiItemIconSource
	{
		uint32_t Icon = 0;
		uint32_t Underlay = 0;
		uint32_t Overlay = 0;
		uint32_t ItemType = 0;
		uint32_t Effects = 0;
		// The player's own object, whose slot is the main pack.
		bool bIsPlayer = false;
		// A spell's icon (the spell bar's, the spellbook's) in place of an item's: Icon is the spell's icon,
		// SpellPowerLevel its formula's power level (1 to 10) and SpellBitfield the spell's bitfield.
		bool bSpell = false;
		uint32_t SpellPowerLevel = 0;
		uint32_t SpellBitfield = 0;
		bool bDrawBackdrop = true;
	};

	// Enum-to-id map categories and values the composition looks art up by.
	inline constexpr uint32_t UiItemBackdropCategory = 0x10000004;
	inline constexpr uint32_t UiItemEffectCategory = 0x10000005;
	inline constexpr uint32_t UiItemFallbackEnumValue = 0x21;
	inline constexpr uint32_t UiPackIconCategory = 7;
	inline constexpr uint32_t UiPackIconValue = 0x10000004;
	// A spell's backdrop by its power level, and its border colour and corner marks.
	inline constexpr uint32_t UiSpellBackdropCategory = 0x10000006;
	inline constexpr uint32_t UiSpellMarkCategory = 0x10000007;

	struct FUiItemIconArt
	{
		// A RenderSurface by id; null when the id is 0 or does not load.
		std::function<const FUiSurface*(uint32_t SurfaceId)> FindImage;
		// The RenderSurface an enum-to-id map names for a value in a category; null when the map
		// has no such value or the surface does not load.
		std::function<const FUiSurface*(uint32_t Category, uint32_t Value)> FindEnumImage;
	};

	// Composes the item's icon as retail does: the type's backdrop, the underlay, then the icon
	// and overlay with the effect art in place of the icon's opaque white. A spell's icon is
	// ClientMagicSystem::CompositeSpellIcon's: the power level's backdrop, the icon blended over it,
	// the border colour (red for a reversed spell) in place of opaque white, then the corner mark
	// (the fellowship mark, else the self-targeted one).
	AC_CORE_API FUiSurface ComposeUiItemIcon(const FUiItemIconSource& Item, const FUiItemIconArt& Art);

	// The item's overlay alone as its front layer shows it: its opaque white (a level digit's fill) is the
	// effect art's, as ComposeUiItemIcon fills it. For a UI that draws the overlay as its own layer.
	AC_CORE_API FUiSurface ComposeUiItemOverlay(const FUiItemIconSource& Item, const FUiItemIconArt& Art);

	// An item drag carries its front layer over the destination. Spells carry their composed spell icon.
	AC_CORE_API FUiSurface ComposeUiDragIcon(const FUiItemIconSource& Item, const FUiItemIconArt& Art);
}
