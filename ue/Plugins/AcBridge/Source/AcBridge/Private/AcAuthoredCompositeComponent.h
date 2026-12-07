#pragma once

#include "Components/ActorComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "AcAuthoredCompositeComponent.generated.h"

class UMeshComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UStaticMesh;
class UStaticMeshComponent;
struct FAcRuntimeRigidRigData;

/**
 * Draws a composite Setup part by part, so the parts that have Remastered kits of their own draw them (#4467).
 * A Setup with no role of its own draws as one merged mesh or one rig that keeps no part identity: a food table
 * of 14 parts (a table, apples, bread, cheese, grapes, a pie) drew wholly retail although every part but one
 * has a kit when placed alone.
 *
 * From the corpus's part table (AcSetupPartTable::Find) this draws a part's retail GfxObj mesh at its canonical
 * frame and scale and attaches UAcAuthoredPropComponent to it under its GfxObj id, exactly as for a bare-part
 * placement: the parts with roles draw their kits and behaviours.
 *
 * - A static source (a merged mesh) draws every part this way; the parts without kits stay retail. The merged
 *   mesh stays hidden as the collision and camera body.
 * - A rigged source (a server chest on its runtime rig, #4475) draws only its kit parts this way, each on its
 *   part's PartNN socket so it follows the rig's animation (a chest lid opening), and collapses that part's bone.
 *   The parts without kits keep drawing on the rig, with the server's recolours.
 *
 * World Art Classic, a held or no-draw object and a mesh change tear the split down and show the source whole.
 * A Setup another presenter owns whole keeps that owner (IsOwnedElsewhere): Cragstone's structure families, a
 * registered Remastered item, and a town remaster that replaces the static itself. A rig the server re-parts
 * (part-swap followers) keeps its own parts.
 */
UCLASS(Transient)
class UAcAuthoredCompositeComponent final : public UActorComponent
{
	GENERATED_BODY()

public:
	UAcAuthoredCompositeComponent();

	/** Split Mesh, a placement of the roleless SetupId, when its part table has a part with a kit. Called
	 *  again for the same source it forwards the pose flags to the parts; a new Setup restarts the split. */
	static void Attach(UMeshComponent& Mesh, uint32 SetupId, bool bResting, bool bNoDraw,
		const UMeshComponent* RoomShell, FName ChestFinish = NAME_None);
	/** End Mesh's split, if it has one, and show it whole (a fixture the mirror later finds is a character). */
	static void Release(const UMeshComponent& Mesh);
	/** Whether any drawn part of this table has a Remastered role of its own. */
	static bool HasRoledPart(const FAcRuntimeRigidRigData& Parts);

	void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	void OnComponentDestroyed(bool bDestroyingHierarchy) override;

private:
	friend class FAcAuthoredCompositeTest;
	friend class FAcAuthoredRiggedCompositeTest;
	friend class FAcRecoloredChestCompositeTest;

	/** Whether another presenter owns this Setup's look whole. */
	static bool IsOwnedElsewhere(const UMeshComponent& Source, uint32 SetupId);
	/** The bone a rigged source's part draws on. */
	static FName PartBone(int32 PartIndex);
	USkeletalMeshComponent* GetRig() const;
	/** The asset Source draws now; another one tears the split down. */
	const UObject* GetDrawnAsset() const;
	void Present(bool bArt);
	/** Resolve every part mesh and build the parts. False while a mesh is loading or the split failed. */
	bool BuildParts();
	/** Create the part components from resolved meshes (null for a part that draws nothing). */
	void BuildFrom(const FAcRuntimeRigidRigData& Parts, TConstArrayView<UStaticMesh*> Meshes);
	void ForwardPose();
	/** Collapse (or show again) the rig's bones of the parts drawn here. */
	void SetPartBonesHidden(bool bHidden);
	/** Give the rig back the tick option the split replaced, once no part follower needs it. */
	void ReleaseBoneRefresh();
	void Restore();
	void Teardown();

	UPROPERTY(Transient)
	TObjectPtr<UMeshComponent> Source = nullptr;

	/** One retail part mesh per drawn part, attached to Source at the part's frame (a rig: on its bone). */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartMeshes;

	/** The GfxObj each of PartMeshes draws, parallel to it. */
	TArray<uint32> PartGfx;
	/** The part-table index each of PartMeshes draws, parallel to it. */
	TArray<int32> PartIndices;
	/** The merged mesh or rig asset the parts stand in for. */
	TWeakObjectPtr<const UObject> SplitAsset;
	TWeakObjectPtr<const UMeshComponent> RoomShell;
	/** The rig's tick option before the split made it refresh every bone, restored with the bones. */
	EVisibilityBasedAnimTickOption PreviousTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	bool bForcedBoneRefresh = false;
	uint32 SetupId = 0;
	FName ChestFinish = NAME_None;
	bool bResting = true;
	bool bNoDraw = false;
	bool bApplied = false;
	bool bFailed = false;
	bool bSourceVisible = true;
	bool bSourceHidden = false;
};
