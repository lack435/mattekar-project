#pragma once

#include "AcCore/AcLandCoordinates.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Misc/Optional.h"

struct FAcMapPlayerState;

namespace AcCore
{
	struct FRegionCalendar;
}

/**
 * Retail's World panel page (the panels window's page 16) and its Map tab (gmMapUI, layout 0x21000026);
 * re/wire/ui-map.md.
 */
namespace AcMapRetail
{
	/** The World page (layout 0x21000027, classic_world): a tab panel with its Map and House tabs and a close button. */
	inline constexpr uint32 WorldLayoutId = 0x21000027u;
	inline constexpr uint32 WorldRootKey = 0x100001F2u;
	inline constexpr uint32 MapTab = 0x100001F3u;
	inline constexpr uint32 HouseTab = 0x100001F4u;
	inline constexpr uint32 CloseButton = 0x100001F5u;
	inline constexpr uint32 MapPage = 0x100001F6u;
	inline constexpr uint32 HousePage = 0x100001F7u;
	inline constexpr uint32 TabOpenState = 0x0Cu;
	inline constexpr uint32 TabClosedState = 0x0Bu;
	inline constexpr uint32 HouseLayoutId = 0x21000025u;
	inline constexpr uint32 HouseTextList = 0x100001E6u;
	inline constexpr uint32 HouseTextEntry = 0x100001E7u;

	/** The Map tab's elements (classic_map, root 0x100001E8). */
	inline constexpr uint32 DateTimeLabel = 0x100001EBu;
	inline constexpr uint32 Map = 0x100001ECu;
	inline constexpr uint32 PlayerIcon = 0x100001EDu;
	inline constexpr uint32 HouseIcon = 0x100001EEu;
	inline constexpr uint32 CoordinateLabel = 0x100001EFu;
	/**
	 * The town hot spots gmMapUI creates under the Map element in PostInit: buttons from the note template (Map_MapNote,
	 * a top-level element of classic_map), each moved and sized over its town's glyph with the town's English name as
	 * its tooltip. They take run-time ids from FirstMapNote on, in table order, outside the layouts' own ids.
	 */
	inline constexpr uint32 MapLayoutId = 0x21000026u;
	inline constexpr uint32 MapNoteTemplate = 0x100001F0u;
	inline constexpr uint32 FirstMapNote = 0xA0000000u;
	/** The thin green outline in a note and in the house marker (Field_ThinGreenOutline): shown while hovered. */
	inline constexpr uint32 NoteOutline = 0x100001F1u;
	struct FMapNote
	{
		/** The box in the Map element's pixels. */
		int32 X = 0;
		int32 Y = 0;
		int32 Width = 0;
		int32 Height = 0;
		const TCHAR* Name = nullptr;
	};
	/** Retail's table of the 53 hot spots, hardcoded in the client as here. */
	TConstArrayView<FMapNote> GetMapNotes();
	/** The markers' sizes in the layout. */
	inline const FIntPoint PlayerIconSize(17, 16);
	inline const FIntPoint HouseIconSize(8, 8);
	/** The Map element's marker box (its UI_Map_MapX0, MapX1, MapY0 and MapY1 properties), in its own pixels. */
	inline constexpr int32 MarkerX0 = 6;
	inline constexpr int32 MarkerX1 = 247;
	inline constexpr int32 MarkerY0 = 8;
	inline constexpr int32 MarkerY1 = 258;

	/** gmMapUI refreshes its markers and labels this often while shown, and once as it shows (seconds). */
	inline constexpr double RefreshSeconds = 5.0;
	/** HouseData's type that retail's map does not mark. */
	inline constexpr int32 UnmarkedHouseType = 4;

	/**
	 * PlaceMarkerOnMap: the corner, in the Map element's pixels, of a marker of MarkerSize for the map coordinates
	 * EastWest and NorthSouth (east and north positive; north is up).
	 */
	FIntPoint PlaceMarker(double EastWest, double NorthSouth, const FIntPoint& MarkerSize);
	/** The coordinates line, "%.1f%s, %.1f%s": north-south then east-west, with no letter for a value of exactly 0. */
	FString FormatCoordinates(double EastWest, double NorthSouth);
	/**
	 * The date and time label, "Date: <date>\nTime: <time>", with GameTime::GetDateTimeString's strings from the region
	 * calendar at the synchronized game time; a space for each without a calendar or a time.
	 */
	FString FormatDateTimeLabel(const AcCore::FRegionCalendar* Calendar, const TOptional<double>& GameTime);
	/**
	 * InqPlayerCoords for a player in CellId: the map coordinates of an outdoor land cell ((lcoord - 1024) / 10 + 0.5);
	 * false in an EnvCell (a dungeon or an interior) or for no cell.
	 */
	using AcCore::FindLandCellCoordinates;
	/**
	 * The map coordinates of a Position (CellId, its landblock-local Origin in metres), through its outside cell as
	 * Position::get_outside_cell_id finds it; false for no cell or a point off the world.
	 */
	bool FindPositionCoordinates(uint32 CellId, double OriginX, double OriginY, double& OutEastWest,
		double& OutNorthSouth);
	/**
	 * Whether the bridge's map snapshot is this frame's reading for this player: valid, of the bridge epoch and player,
	 * and observed on Frame. The bridge publishes a frame before its snapshot, so the one before can still show.
	 */
	bool IsCurrentMapSnapshot(const FAcMapPlayerState& State, uint32 BridgeEpoch, uint32 PlayerIid, uint64 Frame);
}
