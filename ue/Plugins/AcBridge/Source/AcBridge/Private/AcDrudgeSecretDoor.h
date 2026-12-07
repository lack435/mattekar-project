#pragma once

#include "CoreTypes.h"
#include "Math/Vector.h"

class AActor;
class UAcBridgeSubsystem;
class UAcWorldStreamer;
struct AcObject;
struct FAcActorMirrorState;

/** A server-spawned secret door disguised as a wall (#4678, #4729): while it is closed (drawn), each cell beside the
 *  passage-wide opening it stands in that the Drudge kit lines has the opening closed with the kit's stone, facing into
 *  that cell: a junction's mouth reads as its wall unbroken, a passage's end as a closed end. With both sides fitted
 *  the door's own slab stops drawing; otherwise it keeps its retail face toward the unfitted side. An open secret door
 *  is NODRAW and ethereal in AC, so the stone goes with it. The door keeps its collision, camera proxies and server use
 *  throughout. */
namespace AcDrudgeSecretDoor
{
/** doorsecretcultist, doorsecretcultistpit and doorwallvanishing: the doors that are a wall until opened. */
bool IsSecretDoor(uint32 SetupId);
void Reconcile(AActor& Actor, const AcObject& Object, UAcBridgeSubsystem& Bridge, FAcActorMirrorState& State);
/** Whether a closed secret door standing at Door (UE, its floor origin) in CellId has a fitted side the kit's stone
 *  closes, the cells as built now: the coverage audit's question (AcServerObjectOwner). */
bool ClosesFittedMouth(uint32 CellId, const FVector& Door, const UAcWorldStreamer& Streamer);
}
