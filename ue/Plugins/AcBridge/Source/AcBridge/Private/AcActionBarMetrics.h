#pragma once

#include "HAL/Platform.h"

/** The spell bar's measures, shared by the bar (AcActionBar*.cpp) and its slots (AcActionBarSlotWidget.cpp). */
namespace AcActionBarMetrics
{
	/**
	 * A spell slot's tile. #2335 (review 24): the slots abut and the art fills the tile, as the Inventory's do
	 * (ADR 0046 P3-20b): no padding round a slot and no inset round its art, so the pitch is the tile.
	 */
	inline constexpr float SlotSize = 54.0f;
	inline constexpr int32 ArtInset = 0;
	/**
	 * The insertion marker: a 3 unit bar at a cell's leading edge, accent for a drop that lands, negative for one the
	 * bar refuses (ADR 0035 P1, #2191).
	 */
	inline constexpr float InsertMarkerWidth = 3.0f;
	/** The frame's side padding (7 before #2412; 4 gives the tab arrows' glyphs room), and its combat pane's width. */
	inline constexpr float SidePadding = 4.0f;
	inline constexpr float CombatWidth = 720.0f;
	/** The gap before the spell grid's scroll bar, on the side it scrolls along. */
	inline constexpr float ScrollBarGap = 2.0f;
	/**
	 * #2412: the previous and next tab arrows at a sideways row's ends, each a 29 unit Compact button 1 from the slots.
	 * 712 units hold both arrows (60), twelve slots and the room a drop past the last one shows its marker in (#2528 S2:
	 * the grid's slack along its scroll axis, 4), so the default bar is the 720 it always was.
	 */
	inline constexpr float TabArrowWidth = 29.0f;
	inline constexpr float TabArrowGap = 1.0f;
	inline constexpr float GridSlack = 4.0f;
	/** #2528 S2: in the header the arrows flank the strip, narrower; the compact stepper's number between them. */
	inline constexpr float HeaderArrowWidth = 22.0f;
	inline constexpr float TabNumberWidth = 16.0f;
	/**
	 * #2528 S2: the default shape (one row of twelve). The player sizes the bar as large as the screen holds: the room is
	 * the limit, and this bound (past any screen at 54-unit slots) only keeps a hand-edited profile's size sane.
	 */
	inline constexpr int32 DefaultColumns = 12;
	inline constexpr int32 MaxColumns = 64;
	inline constexpr int32 MaxRows = 64;
}
