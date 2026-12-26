#pragma once

#include "AcDomain.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "AcRigShadowDomain.generated.h"

class USkeletalMeshComponent;
class UWorld;

/**
 * Lets a mirrored rig that holds still keep its virtual shadow map pages (#9677). The engine takes every skeletal mesh
 * for deforming on every frame and redraws the pages under it even when its pose has not changed; a chest, a door or
 * a standing statue in a furnished dungeon cost most of its shadow draws that way. A kept rig asks for no redraw of
 * its own; this domain asks for one in the very frame that anything its shadow shows changes: its pose, level of
 * detail or materials. One with a masked material redraws every frame. It looks after everything has ticked, just
 * before the frame's changes go to the renderer, so its place in the domain order does not matter. A move, a new
 * mesh, hiding and showing reach the shadow through the engine as before. ac.RigShadowPages 0 redraws every frame.
 */
UCLASS()
class UAcRigShadowDomain final : public UAcDomain
{
	GENERATED_BODY()

public:
	//~ UAcDomain
	void Initialize(UAcBridgeSubsystem& Owner) override;
	void Deinitialize() override;

	/** Look after Rig's shadow until it is destroyed. Call before it registers, so its proxy is made once. */
	void Keep(USkeletalMeshComponent& Rig);

private:
	friend class FAcRigShadowTest;

	struct FKept
	{
		TWeakObjectPtr<USkeletalMeshComponent> Rig;
		uint32 PoseRevision = 0;
		int32 Level = INDEX_NONE;
		/** Which materials it wears; 0 before the first look. */
		uint32 Materials = 0;
		/** A material moves its vertices or cuts holes that may move by themselves (a dissolve's dither, a scroll). */
		bool bMaterialMoves = false;
		/** How many more frames it redraws after the last change. */
		int32 RedrawFrames = 0;
	};
	void RedrawChanged(UWorld* World);
	/** Whether Kept's shadow must be drawn again this frame. Takes note of what it shows now. */
	static bool NoteChange(FKept& Kept, const USkeletalMeshComponent& Rig);

	TArray<FKept> Rigs;
	FDelegateHandle BeforeSend;
};
