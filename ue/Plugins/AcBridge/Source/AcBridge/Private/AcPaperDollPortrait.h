#pragma once

#include "AcUiInventoryModel.h"
#include "AcCore/AcCreateObject.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "ac_bridge_protocol.h"

// The pure pieces of the Inventory's paper-doll figure (UAcPaperDollPortraitDomain, issues #1944 and #2914): what the
// player's own character wears this frame, and retail's body regions (gmPaperDollUI): which of the figure's parts
// each region is, which worn item answers for it, and which regions an item covers.
namespace AcPaperDollPortrait
{
	/**
	 * Retail's paper doll turns its figure to heading 191.37 (gmPaperDollUI RedressCreature); the character
	 * preview faces the camera at 90, so the figure stands 11.37 degrees past that, and never turns.
	 */
	constexpr float DefaultYawDegrees = 101.37f;

	/** One object's customization, lifted out of a frame with its palettes local (palette_index into Palettes). */
	struct FComposition
	{
		TArray<AcPartSwap> PartSwaps;
		TArray<AcTextureOverride> TextureOverrides;
		TArray<AcPalShift> PaletteShifts;
		TArray<AcPalette> Palettes;
		TArray<AcCore::FTextureMapChange> PartTextureChanges;
		/** Changes whenever what the object wears or its colours change; nothing else moves it. */
		uint32 Signature = 0;
	};

	/**
	 * ObjectId's part swaps, texture overrides and palette shifts from Frame, each shift's palette copied
	 * and its palette_index renumbered into OutComposition.Palettes. False (OutComposition incomplete) when
	 * a shift names a palette the frame does not carry (a crowded frame ran out of palettes): hold the last
	 * dress rather than show the character in its base colours.
	 */
	bool CollectObjectComposition(const AcBridgeFrame& Frame, uint32 ObjectId, FComposition& OutComposition,
		TConstArrayView<AcCore::FTextureMapChange> PartTextureChanges = {});

	/**
	 * Each part's equipped item the bridge attributed it to (AC_PART_SOURCE_ITEM_VALID): what the figure shows
	 * there. A part with no unique source is absent.
	 */
	TMap<int32, int64> CollectPartSources(const FComposition& Composition);
	/** The player's published part sources, without collecting the texture and palette payloads. */
	void CollectPartSources(const AcBridgeFrame& Frame, uint32 ObjectId, TMap<int32, int64>& OutSources);

	/**
	 * Retail's body regions, as its click map names them (gmPaperDollUI GetPaperDollItemUnderMouse): each the
	 * coverage bits of the armour and the clothing worn there (the chest is 0x202: chest armour 0x200, a shirt's
	 * chest 0x2). Every one of them together is AllRegions.
	 */
	constexpr uint32 HeadRegion = 0x00000001u;
	constexpr uint32 ChestRegion = 0x00000202u;
	constexpr uint32 AbdomenRegion = 0x00000404u;
	constexpr uint32 UpperArmsRegion = 0x00000808u;
	constexpr uint32 LowerArmsRegion = 0x00001010u;
	constexpr uint32 HandsRegion = 0x00000020u;
	constexpr uint32 UpperLegsRegion = 0x00002040u;
	constexpr uint32 LowerLegsRegion = 0x00004080u;
	constexpr uint32 FeetRegion = 0x00000100u;
	constexpr uint32 AllRegions = 0x00007FFFu;
	/** Selecting the player also lights parts outside the click-map regions. */
	constexpr uint32 WholeFigure = 0x7FFFFFFFu;
	/** The body region encoded by an opaque click-map pixel, or zero over blank space. */
	uint32 RegionFromClickMapPixel(uint32 Color);

	/** The region the figure's part Part (a player setup's part index) is in; 0 for none (a part retail never lights). */
	uint32 RegionOfPart(int32 Part);
	/** Adds the parts of every region Regions touches (retail's part selection lighting's parts) to OutParts. */
	void AppendRegionParts(uint32 Regions, TArray<int32>& OutParts);

	/**
	 * The worn item that answers for Region: the one the figure shows on the region's parts (PartSources), else
	 * the outermost (armour over clothing; of equals, the last worn, as retail's DetermineHigherPriority with no
	 * priority known); 0 when nothing is worn there (retail's doll answers with the player then).
	 */
	int64 FindUpperWornItem(const TArray<FAcUiInventoryItem>& Worn, uint32 Region, const TMap<int32, int64>& PartSources);
	/** The regions Iid answers for (retail's GetSelectionMaskFromObject): those a selection of it lights. */
	uint32 CoveredRegions(const TArray<FAcUiInventoryItem>& Worn, int64 Iid, const TMap<int32, int64>& PartSources);
}
