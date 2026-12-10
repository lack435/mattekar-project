#pragma once

#include "Containers/Map.h"
#include "Math/Vector2D.h"
#include "Styling/SlateTypes.h"

class UProgressBar;
class UTexture2D;
struct FSlateBrush;

/**
 * #7636 (the Classic interface theme): retail's own window art, read from the player's
 * DATs on this machine through the Original View library (FAcRetailUiLibrary), never shipped or committed.
 * Game thread only. Every lookup is null while the DATs are missing or an image does not decode, so a caller
 * always keeps its kit drawing as the fallback.
 */
namespace AcUiClassicArt
{
	/** The pieces of retail's locked window frame (re/wire/ui-layout-state.md "Locked frame"), in this order. */
	enum class EFramePiece : uint8
	{
		TopLeft,
		Top,
		TopRight,
		Left,
		Right,
		BottomLeft,
		Bottom,
		BottomRight,
		Count,
	};

	/** Retail's window frame and panel ground, each a brush at its image's own pixel size. */
	struct FWindowArt
	{
		/** The panel ground every retail page lies on (image 0x06004CC2), tiled. */
		const FSlateBrush* Ground = nullptr;
		/** The frame's corners and edges; a corner draws at its size, an edge is stretched along its side. */
		const FSlateBrush* Pieces[static_cast<int32>(EFramePiece::Count)] = {};
	};

	/** The window art, or null while it is not available (no DATs, or a piece did not decode). */
	const FWindowArt* FindWindowArt();

	/** One retail image by its 0x06 id as a brush at its own size; null when it does not resolve. */
	const FSlateBrush* FindImage(uint32 SurfaceId);

	/**
	 * Three retail images of one height (a left cap, a middle, a right cap: retail's meters) joined into one box brush
	 * whose caps keep their width while the middle stretches; null when any does not resolve.
	 */
	const FSlateBrush* FindThreeSlice(uint32 LeftId, uint32 MiddleId, uint32 RightId);

	/**
	 * Retail's icon for a skill (its id in the skill table) or for an attribute or vital (the character model's id, as
	 * the retail character pages take it), as a texture; null when it does not resolve.
	 */
	UTexture2D* FindSkillIcon(uint32 Skill);
	UTexture2D* FindAttributeIcon(uint32 Attribute, bool bVital);

	/** The vitals, in the order retail's meters list them. */
	enum class EVital : uint8
	{
		Health,
		Stamina,
		Mana,
	};

	/**
	 * Dress Bar for the theme in effect: in Classic, retail's meter art for Vital (fill and background, the fill colour
	 * white, as the art carries its own); otherwise the bar's own style, which StockStyles keeps while the art is on.
	 * True while the retail art is on (the caller then paints no fill colour of its own).
	 */
	bool ApplyMeterStyle(UProgressBar& Bar, EVital Vital, TMap<UProgressBar*, FProgressBarStyle>& StockStyles);
}
