#pragma once

#include "AcCharacterLod.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Math/IntPoint.h"

struct FAcCreaturePilotPartMotion;

/**
 * A creature pilot's render mesh cut into rigid islands at its retail joints (#4491). Retail clips carry
 * parts out of their sockets (the Undead death scatters head, arms and legs; the Olthoi trade blades between
 * forearms), and one smoothly skinned body cannot follow both sides of an open joint without stretching.
 *
 * Each vertex belongs to the island of the bone group (the Local part its bones ride) that carries most of its
 * weight; each triangle to the island its corners weigh most toward, a corner from another island taking a copy
 * of its vertex. Where an island's vertex is weighted to a bone of another group, it weighs a ghost of that bone
 * instead: a bone appended after the authored ones that stands where the source bone would be if it moved with
 * the island. While every joint holds, a ghost sits exactly on its source bone and the mesh draws as the authored
 * one did; when a joint opens, every island moves rigidly with its own part and the seam parts cleanly.
 *
 * Each closed ring a cut leaves in an island is capped with the body material (#4521), so a part that comes away is
 * closed rather than showing the mesh's inside; while the joint holds, the two islands' caps meet inside the body.
 * Holes the authored mesh already has stay open.
 */
struct FAcCreaturePilotSplit
{
	/** The authored mesh with its vertices split by island: the authored bones first, in their order, then the ghosts.
	 *  Its authored triangles keep their order within each section, each section's caps after them. */
	FAcRuntimeSkeletalMeshData Render;
	/** Its coarser levels of detail (#4527), each split the same way on Render's bones, ghosts included, and the
	 *  payload's measured rule for drawing them (lods.json; empty without levels). */
	TArray<FAcRuntimeSkeletalMeshData> Coarser;
	FAcCharacterLodRule Lods;
	/** Per ghost (render bone AuthoredBones + I): X the authored bone it copies, Y an authored bone of the island it
	 *  serves (whose Local part moves it). */
	TArray<FIntPoint> Ghosts;
	/** Per level, Render first then each of Coarser: the first vertex its caps added (its vertex count when it has none).
	 *  A triangle with a corner from there on is a cap inside the body, not authored surface. */
	TArray<int32> CapStarts;
	int32 AuthoredBones = 0;
	/** Whether Render is a split body (it may need no ghosts); false for a body drawn whole after a failed split, whose
	 *  parts must then stay attached. */
	bool bSplit = false;
};

namespace AcCreaturePilotSeams
{
	/** The ghost bone budget: the runtime mesh's skin weights hold an 8-bit bone index. */
	constexpr int32 MaxRenderBones = 256;

	/**
	 * Split Authored by GroupOfBone (one entry per bone: the Local part, or for a humanoid the role, it rides). A mesh
	 * whose islands need no ghosts comes back unchanged with none. False (OutError set) when the groups do not cover
	 * every bone, the rig is not rooted at bone 0, or the ghosts would pass MaxRenderBones.
	 */
	bool Split(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<int32> GroupOfBone, FAcCreaturePilotSplit& Out,
		FString& OutError);
	/** As above, with the authored coarser levels of detail (on the same bones), split onto one shared set of ghosts.
	 *  bCapCuts false leaves each cut open: a garment is open cloth, where a cap would span a skirt's hem ring. */
	bool Split(const FAcRuntimeSkeletalMeshData& Authored, TConstArrayView<FAcRuntimeSkeletalMeshData> Coarser,
		TConstArrayView<int32> GroupOfBone, FAcCreaturePilotSplit& Out, FString& OutError, bool bCapCuts = true);

	/**
	 * The render pose for a solved pose. Fitted holds the authored bones (component space); PartMotion how each Local
	 * part moved them (FAcCreaturePilotFit::Solve; empty when every joint holds); BoneParts the Local part of each
	 * authored bone. A ghost is its source bone posed as if it rode its island's part instead of its own.
	 */
	void PoseRender(TConstArrayView<FTransform> Fitted, const FAcCreaturePilotPartMotion& PartMotion, TConstArrayView<int32> BoneParts,
		TConstArrayView<FIntPoint> Ghosts, TArray<FTransform>& OutRender);

	/** The Local part of each render bone: an authored bone's own, a ghost's source bone's (worn layers cut a body by
	 *  where a vertex's weight sits, which a ghost does not change). */
	TArray<int32> RenderBoneParts(TConstArrayView<int32> BoneParts, TConstArrayView<FIntPoint> Ghosts);
}
