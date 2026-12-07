#pragma once

#include "CoreMinimal.h"
#include "Components/StaticMeshComponent.h"
#include "AcPartFollowerComponent.generated.h"

/**
 * A per-part follower static mesh the object mirror attaches to a character/creature rig to render
 * swapped-in equipment gfx (ADR 0005 armor composition) -- one component per part slot, bound to the
 * leader's bone_NN / Part%02d bone.
 *
 * Identity is the TYPE plus the SlotIndex field, NOT the UObject name. The followers used to be named
 * "AcPartS_%02d" and their slot was recovered with FCString::Atoi(Name.Mid(8)); a fixed deterministic
 * name meant that recreating a slot's follower after a teardown -- while the previous same-named object
 * was still pending GC with live render resources -- hit StaticAllocateObject's "overwrite" branch and
 * synchronously flushed rendering commands on the GAME THREAD (issue #846: the "Gamethread hitch waiting
 * for resource cleanup on a UObject overwrite" firehose). Carrying the slot as a real field frees the
 * UObject name to be unique (MakeUniqueObjectName), so a fresh follower can never collide with a ghost,
 * and lets every lookup use Cast<UAcPartFollowerComponent> + SlotIndex instead of string parsing.
 */
UCLASS()
class ACBRIDGE_API UAcPartFollowerComponent : public UStaticMeshComponent
{
	GENERATED_BODY()

public:
	/** The part/equipment slot this follower renders (the cooked path's Slot, the runtime path's Part --
	 *  the same 0-based index into the setup's part roster; formerly encoded in the "AcPartS_NN" name).
	 *  Transient like the component itself; set at creation and never serialized. */
	UPROPERTY(Transient)
	int32 SlotIndex = INDEX_NONE;

	/** GfxObj backing this follower. Runtime composition uses it to recover the ACSM
	 * material binding without an imported gfx_meshes.json object-path map. */
	UPROPERTY(Transient)
	uint32 SourceGfxDid = 0;
};
