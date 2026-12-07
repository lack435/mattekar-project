#include "AcRetiredMarkers.h"

#include "AcDrudgeCitadel.h"
#include "AcWorldStreamerTypes.h"

/** One bare marker placement a reviewed dressing owns, where no rule of its set names it. */
struct FAcOwnedMarker
{
	uint32 CellId = 0;
	uint32 PlacementId = 0;
	uint32 ModelId = 0;
};

static constexpr FAcOwnedMarker OwnedMarkers[] = {
	// Glenden Wood: two white floor markers whose hard discs lit the fitted masonry (#4335).
	{0x01E303C0, 0xC00001EB, 0x020001CA},
	{0x01E303BA, 0xC00001EA, 0x020001CA},
	// Mount Ingot's large chamber (#4992): four floor markers 3 cm up, with 7.8 m and 10.4 m of reach, lit the foot
	// of the earthen banks as a bright wedge with no fixture to explain it. The adjoining passage lights keep the
	// chamber lit; the EarthTunnel set's large-room lighting (#4973) is its own.
	{0x64480142, 0xC000000B, 0x02000364},
	{0x6448014F, 0xC000000C, 0x02000364},
	{0x64480143, 0xC0000050, 0x02000839},
	{0x64480151, 0xC0000051, 0x02000839},
};

bool AcRetiredMarkers::IsOwned(const FAcEnvCell& Cell, uint32 FullCellId, const FAcScenePlacement& Placement,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell)
{
	for (const FAcOwnedMarker& Owned : OwnedMarkers)
	{
		if (Owned.CellId == FullCellId && Owned.PlacementId == Placement.PlacementId && Owned.ModelId == Placement.ModelId)
		{
			return true;
		}
	}
	// The stone-and-timber set's corner passage torch owns the white floor marker in its long arm.
	return AcDrudgeCitadel::IsRetiredCornerMarker(Cell, Placement.ModelId, FindCell);
}
