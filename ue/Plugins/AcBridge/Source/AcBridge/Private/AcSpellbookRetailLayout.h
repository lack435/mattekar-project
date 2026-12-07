#pragma once

#include "HAL/Platform.h"

/** Retail's spellbook, the panels window's page 13 (layout 0x21000034; re/wire/ui-spellbook.md). */
namespace AcSpellbookRetail
{
	inline constexpr uint32 LayoutId = 0x21000034u;
	inline constexpr uint32 RootKey = 0x100002A8u;

	/** The tab panel's tabs and the pages they show, and the page's close button. */
	inline constexpr uint32 SpellbookTab = 0x100002A9u;
	inline constexpr uint32 ComponentsTab = 0x100002AAu;
	inline constexpr uint32 SpellbookPage = 0x100002ACu;
	inline constexpr uint32 ComponentsPage = 0x100002ADu;
	inline constexpr uint32 CloseButton = 0x100002ABu;
	inline constexpr uint32 TabOpenState = 0x0Cu;
	inline constexpr uint32 TabClosedState = 0x0Bu;

	/** gmSpellbookUI: the spell list, the filter check boxes and the Delete button. */
	inline constexpr uint32 SpellList = 0x10000295u;
	inline constexpr uint32 DeleteButton = 0x100002A5u;

	inline constexpr uint32 ComponentsLayout = 0x21000033u;
	inline constexpr uint32 ComponentList = 0x10000464u;
	inline constexpr uint32 ComponentHeader = 0x10000466u;
	inline constexpr uint32 ComponentRow = 0x10000467u;
	inline constexpr uint32 ComponentIcon = 0x10000468u;
	inline constexpr uint32 ComponentName = 0x10000469u;
	inline constexpr uint32 ComponentCount = 0x1000046Au;
	inline constexpr uint32 ComponentLevel = 0x1000046Bu;
	inline constexpr uint32 ComponentCategoryText[] = {
		0x010D2D73u, 0x0A965D33u, 0x0AA95313u, 0x0429F2BCu, 0x08A4D6A3u, 0x0E213633u, 0x0AAEE2D3u,
	};

	/** A filter check box and the bit of the spellbook filter word it sets (IsFilteredOut, ResetFilterButtons). */
	struct FFilter
	{
		uint32 ElementId = 0;
		uint32 Bit = 0;
	};
	inline constexpr FFilter Filters[] = {
		{0x10000298u, 0x1u},    // Creature
		{0x10000299u, 0x2u},    // Item
		{0x1000029Au, 0x4u},    // Life
		{0x1000029Bu, 0x8u},    // War
		{0x100005C0u, 0x2000u}, // Void
		{0x1000029Cu, 0x10u},   // levels I to VIII
		{0x1000029Du, 0x20u},
		{0x1000029Eu, 0x40u},
		{0x1000029Fu, 0x80u},
		{0x100002A0u, 0x100u},
		{0x100002A1u, 0x200u},
		{0x100002A2u, 0x400u},
		{0x1000054Eu, 0x800u},
	};
	/** The school bits by school number (1 War, 2 Life, 3 Item, 4 Creature, 5 Void). */
	inline constexpr uint32 SchoolBits[] = {0x8u, 0x4u, 0x2u, 0x1u, 0x2000u};
	/** Level I's bit; level N's is this shifted N - 1 (level IX's, 0x1000, has no check box). */
	inline constexpr uint32 FirstLevelBit = 0x10u;
	inline constexpr int32 MaxLevel = 9;
}
