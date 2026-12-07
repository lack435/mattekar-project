#pragma once

#include "HAL/Platform.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FAcEnvCell;
struct FAcScenePlacement;

/**
 * Retail bare light markers (a setup with a light and nothing to draw) that a Remastered dressing owns (#4992).
 *
 * Bare markers are how retail lights its dungeons: about 75,000 of them stand in 71,000 dungeon cells, 67,000 of
 * which have no other light, and two thirds sit 3 cm above the floor. So Remastered never retires them by default.
 * A marker goes dark only where a dressing owns its light: the dressing relights the spot, or its geometry turns the
 * marker's light into an artifact (a floor-level light grazing a fitted bank, a hard disc on a fitted floor).
 *
 * Ownership comes in two forms. A whole cell: an Olthoi whole-room remaster owns every unclaimed light in its cell,
 * decided live on its shell (AcOlthoiWholeRoom::OwnsLighting, #4225). A marker: this module, decided once when the
 * cell streams in. The streamer tags such a marker's holder (Tag); UAcSetupLightService keeps it dark while World Art
 * is Remastered, and Classic draws it as retail does. The prefab light rules and the Tomb kit do not count it as a
 * light that is already there.
 */
namespace AcRetiredMarkers
{
	/** On the holder of a bare marker a dressing owns. */
	inline const FName Tag(TEXT("MattekarRetiredDungeonMarker"));

	/**
	 * Whether a dressing owns the light of this static placement standing in Cell (FullCellId), so it goes dark under
	 * Remastered World Art. FindCell returns another cell of the same landblock by index.
	 */
	bool IsOwned(const FAcEnvCell& Cell, uint32 FullCellId, const FAcScenePlacement& Placement,
		TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
