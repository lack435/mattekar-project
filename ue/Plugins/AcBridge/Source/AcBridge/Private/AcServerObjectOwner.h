#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"

class AActor;
class UAcWorldStreamer;
class UWorld;

/** The Remastered owners of server-spawned objects, and which one takes an object where it stands (#4727). The
 *  mirror attaches the skeletal owners from the same table the coverage audit asks, so the audit cannot report an
 *  owner the game would not attach, nor miss one it would. */
namespace AcServerObjectOwner
{
/** Attach every skeletal owner that takes SetupId to a newly bound animated fixture (each owner checks itself). */
void AttachSkeletal(AActor& Actor, uint32 SetupId);
/** The owner that takes a server object drawing SetupId at Location (UE) in CellId, the surrounding cells as built
 *  now; null when it keeps its retail art there. Owners chosen by Setup alone answer anywhere; the secret doors need
 *  their mouth's cells built. A composite's per-part kits are not counted. */
const TCHAR* Find(const UWorld& World, uint32 SetupId, uint32 CellId, const FVector& Location, const UAcWorldStreamer& Streamer);
}
