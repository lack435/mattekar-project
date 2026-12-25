#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Templates/Function.h"

class UAcBridgeSubsystem;
class UPrimitiveComponent;
class UStaticMesh;
namespace AcCore { struct FDatSetup; }

/**
 * ADR 0062 / #8621: a season changes how a placement looks, never whether it is there. Collision comes from retail
 * data and the client sim, which stay authoritative, so a placement that collides must stay visible in every season.
 * This is the one gate every seasonal hide, retire or whole-visual swap goes through:
 *
 * - C++ hides (UAcDefaultAnimatedSceneryComponent's winter hide) and opt-ins that let a material cull a whole
 *   placement (the ground flowers' winter mask) ask MayVanish first.
 * - Materials that can retire a whole placement (the tall fern's dieback, the water lily's retire and collapse) read
 *   AcPrimitiveDataSlots::SeasonVanishAllowed, which only BindVanishPermission writes. Its default 0 keeps the
 *   placement, so a component nobody asked about can never vanish.
 * - A seasonal mesh swap (the bare-tree wood) must land on IsVisibleReplacement.
 *
 * Partial responses (shed leaves, culled blooms, browning, snow) need no permission: the placement stays drawn.
 */
namespace AcSeasonCollisionGuard
{
	/** The rule itself: only a placement with no collision may vanish for a season. */
	inline bool MayVanish(bool bCollides)
	{
		return !bCollides;
	}

	/** Retail collision of a Setup: a cylinder or sphere, or a part whose GfxObj has a physics BSP. A part that is not
	 *  a GfxObj counts as colliding. */
	bool SetupCollides(const AcCore::FDatSetup& Setup, TFunctionRef<bool(uint32 GfxObjId)> GfxObjHasPhysics);

	/** Whether GfxObj record GfxObjId carries a physics BSP (its flags' bit 0). A record that does not decode whole, or
	 *  is another id, counts as colliding. */
	bool GfxObjRecordHasPhysics(TConstArrayView<uint8> Record, uint32 GfxObjId);

	/**
	 * Whether ModelId (a 0x01 GfxObj or 0x02 Setup) collides in the portal DAT under DatDirectory, through any active
	 * server DAT overlay. Anything it cannot read (no DATs, a missing or malformed record, another kind of id) counts
	 * as colliding, so the guard fails visible. Cached per directory and Portal overlay generation.
	 */
	bool ModelCollidesIn(const FString& DatDirectory, uint32 ModelId);

	/** ModelCollidesIn for the session's DATs (AcResolveSessionDatDirectory). */
	bool ModelCollides(const UAcBridgeSubsystem* Subsystem, uint32 ModelId);

	/** Writes AcPrimitiveDataSlots::SeasonVanishAllowed. Generated dressing (no collision) passes true; retail placements MayVanish. */
	void BindVanishPermission(UPrimitiveComponent& Component, bool bMayVanish);

	/** BindVanishPermission for a retail model in the session's DATs; returns the permission it wrote. */
	bool BindVanishPermission(UPrimitiveComponent& Component, const UAcBridgeSubsystem* Subsystem, uint32 ModelId);

	/** Whether a seasonal replacement mesh still draws something: built render data with triangles and real bounds. */
	bool IsVisibleReplacement(const UStaticMesh& Mesh);
}
