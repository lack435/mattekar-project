#pragma once

#include "HAL/Platform.h"

class UPrimitiveComponent;
class UWorld;
namespace AcDungeonAmbientChannels { enum class EReceiver : uint8; }

/** The one list of Remastered wall art (murals, paintings, signs) that is not lit as a loose prop. */
namespace AcWallArtAmbient
{
	/** The receiver for an authored placement in a room, including listed wall art. */
	AcDungeonAmbientChannels::EReceiver IndoorReceiver(uint32 ModelId);

	/** Gives a placed Remastered model its share of the ambient: the listed one, or the prop share when it is not
	 *  listed or ac.WallArtAmbient is off. ModelId is the placed model, a Setup (0x02) or a GfxObj (0x01).
	 *  bOutdoors is whether it stands in the open, in no building or dungeon cell: a crest banner there takes
	 *  ac.OutdoorBannerAmbientScale. */
	void Select(UPrimitiveComponent& Component, uint32 ModelId, bool bOutdoors = false);

	/** The share a crest banner in the open takes now, or 0 when it is lit as a prop: the cvar says so, or the
	 *  lighting quality has no Lumen indirect light to share out. */
	float OutdoorBannerShare();
	/** Puts OutdoorBannerShare on every crest banner already hung in the open. */
	void RefreshOutdoorBanners(const UWorld& World);
	/** Whether Select lit this as a crest banner in the open, on the native share its material then brings down. */
	bool IsOutdoorBanner(const UPrimitiveComponent& Component);
	/** AcDungeonAmbientChannels::SelectOccupant for a mirrored object's piece. A banner the server plants as a creature
	 *  keeps the banner's share: the occupant share on top of it would darken the cloth twice. */
	void SelectOccupant(UPrimitiveComponent& Component, bool bOccupant);
}
