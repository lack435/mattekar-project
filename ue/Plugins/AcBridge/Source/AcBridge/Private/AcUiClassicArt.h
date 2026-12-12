#pragma once

#include "Containers/Map.h"
#include "Math/Vector2D.h"
#include "Styling/SlateTypes.h"

class UProgressBar;
class UTexture2D;
struct FSlateBrush;
namespace AcOriginalView { struct FDatSource; }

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
		/** Retail's textured panel ground (image 0x060022BA, else the flat 0x06004CC2), tiled. */
		const FSlateBrush* Ground = nullptr;
		/** The title's box (image 0x06004CFA: a black bar in a gold edge, its top corners cut); stretches. */
		const FSlateBrush* TitleBar = nullptr;
		/** The frame's corners and edges; a corner draws at its size, an edge is stretched along its side. */
		const FSlateBrush* Pieces[static_cast<int32>(EFramePiece::Count)] = {};
	};

	/** A window's own ground where retail gives that panel one (layout 0x21000023's for the inventory). */
	enum class EGround : uint8
	{
		Panel,
		Inventory,
	};

	/** The ground for Ground: the inventory's stone cave, stretched under the window, else FWindowArt's. */
	const FSlateBrush* FindGround(EGround Ground);

	/** An empty item slot's well (ItemSlot_Generic, image 0x06004D20); null unless Classic is in effect. */
	const FSlateBrush* FindEmptyItemSlot();

	/** The window art, or null while it is not available (no DATs, or a piece did not decode). */
	const FWindowArt* FindWindowArt();

	/** One retail image by its 0x06 id as a brush at its own size; null when it does not resolve. */
	const FSlateBrush* FindImage(uint32 SurfaceId);

	/**
	 * Three retail images of one height (a left cap, a middle, a right cap: retail's meters) joined into one box brush
	 * whose caps keep their width while the middle stretches; null when any does not resolve.
	 */
	const FSlateBrush* FindThreeSlice(uint32 LeftId, uint32 MiddleId, uint32 RightId);

	/** A kit control's state, for the retail control art below. */
	enum class EControlState : uint8
	{
		Normal,
		Hovered,
		Pressed,
		Disabled,
	};

	/**
	 * Retail's control art for the kit's controls (re/wire/ui-layout-dat.md's shared templates, layouts 0x2100003E,
	 * 0x21000040 and 0x2100004D). Each is null unless the Classic theme is in effect and the image resolves, so a kit
	 * style keeps its own drawing otherwise.
	 */
	/** A push button: retail's blue bar (Button_BlueBar), or its red bar for a destructive one; stretches across. */
	const FSlateBrush* FindBarButton(EControlState State, bool bDestructive);
	/**
	 * #7687: the light a bar button takes under the pointer, as retail's rollover: a soft white round glow, tinted and
	 * drawn over the button's middle with ESlateDrawEffect::PreMultipliedAlpha so it adds to the art (its alpha is zero).
	 */
	const FSlateBrush* FindHoverGlow();
	/** A tab: retail's Tab_Blue, open (the selected tab) or closed; stretches across. */
	const FSlateBrush* FindTab(bool bOpen);
	/** The rule a page strip's tabs stand on (#7687): the authored kit's only, retail's tabs have none; tiled across. */
	const FSlateBrush* FindTabRule();
	/** The vertical scroll bar's track (VScrollbar_16), tiled down. */
	const FSlateBrush* FindScrollTrack();
	/** The vertical scroll bar's thumb (its top, middle and bottom pieces); stretches down. */
	const FSlateBrush* FindScrollThumb(EControlState State);
	/** A check box's box, checked or not (the stock 13 x 13 surfaces). */
	const FSlateBrush* FindCheckBox(bool bChecked);
	/** A list's selected row (the spellbook's selection, image 0x06001397); stretches, keeping its edge. */
	const FSlateBrush* FindSelectedRow();
	/** A document page's paper (a journal page, the kit's page plate): retail's parchment (image 0x0600126F); tiled. */
	const FSlateBrush* FindParchment();

	/**
	 * The icon for a skill (its id in the skill table) or for an attribute or vital (the character model's id, as the
	 * retail character pages take it), as a texture; null when it does not resolve. Classic shows retail's own; any
	 * other theme shows the promoted Remastered icon for retail's DID when Interface Art is Remastered (#7662), read
	 * through WorldContext's rendition catalog, and retail's while there is none. A skill retail's table does not draw
	 * (a server's own, as Dark Destiny's re-added weapon skills) takes the icon a native session's own DATs name.
	 */
	UTexture2D* FindSkillIcon(uint32 Skill, const UObject* WorldContext);
	/** FindSkillIcon with the session's DATs given: Session is a native session's source, else empty. */
	UTexture2D* FindSkillIcon(uint32 Skill, const AcOriginalView::FDatSource& Session, const UObject* WorldContext);
	UTexture2D* FindAttributeIcon(uint32 Attribute, bool bVital, const UObject* WorldContext);

	/**
	 * An item's overlay (OverlayDid, an 0x06 icon) as retail's icon shows it, for any theme: its opaque white (an
	 * Aetheria's level digit's fill) is the effect art's for UiEffects (re/wire/ui-items.md). The icon corpus keys that
	 * white out, as a base icon's white contour is the effect rim's, which left a level digit an empty outline. Null
	 * when the overlay has no opaque white (the corpus texture is right) or does not resolve (no DATs).
	 */
	UTexture2D* FindItemOverlay(uint32 OverlayDid, uint32 UiEffects);

	/**
	 * The radar's art (#7636): the authored kit's disc, bezel ring and compass plaque, else retail's radar (layout
	 * 0x21000074: its disc with the ring drawn in, and its lettered compass tokens). Both put the contacts inside five sixths
	 * of the disc's radius, where the ring's inside edge falls.
	 */
	struct FRadarArt
	{
		/** The disc, drawn across the whole radar under the dungeon map and the contacts. */
		const FSlateBrush* Disc = nullptr;
		/** The bezel ring, drawn over the disc's edge after the map; null with retail's art, whose disc has its ring. */
		const FSlateBrush* Ring = nullptr;
		/** The compass plaques, north, east, south and west. */
		const FSlateBrush* Plaques[4] = {};
		/** Whether the plaques carry their letters (retail's tokens), or the radar writes them (the authored plaque). */
		bool bLetteredPlaques = false;
		/** The coordinates line's ground: the title box, or retail's tiled dark ground. */
		const FSlateBrush* CoordinatesPlate = nullptr;
	};

	/** The radar's art while Classic is in effect, complete or null (another theme, or a piece missing). */
	const FRadarArt* FindRadarArt();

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
