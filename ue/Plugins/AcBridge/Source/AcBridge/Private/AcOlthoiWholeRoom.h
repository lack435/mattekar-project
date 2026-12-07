#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UMeshComponent;
class UStaticMeshComponent;
struct FAcEnvCell;

/**
 * An Olthoi kit that remasters a whole room owns that room's lighting (#4225): while it is shown, every
 * retail setup light standing in the cell goes dark unless a remastered owner claims it (the lilac, the
 * acid basin, the fire kit, a lamp, a drawn replacement); anything that should light its surroundings
 * brings or claims its own light. A partial cladding (a hive mouth that keeps its native floor, a tunnel's
 * room transition) does not, and keeps its retail lights.
 */
namespace AcOlthoiWholeRoom
{
	/** Mark Shell as remastered whole by the kit that just bound it. */
	void Mark(UStaticMeshComponent& Shell);
	/** Whether Shell's whole-room remaster is shown now (World Art Remastered, its additions drawn). */
	bool OwnsLighting(const UMeshComponent& Shell);
	/**
	 * The Olthoi kit that recognizes Cell, in the order the kits try them, as "kit:profile" (empty when
	 * none does), and whether that profile remasters the whole room. Recognition is each kit's own
	 * matching on the cell data; binding also needs its assets and finish slots (diagnostics).
	 */
	FString Recognize(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell, bool& bOutWholeRoom);
}
