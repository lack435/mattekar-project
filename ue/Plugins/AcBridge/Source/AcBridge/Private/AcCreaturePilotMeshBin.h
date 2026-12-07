#pragma once

#include "AcCreaturePilotFit.h"
#include "AcCreaturePilotSeams.h"
#include "AcRuntimeSkeletalMesh.h"
#include "Containers/ArrayView.h"

/**
 * What a creature payload's meshes become once read and cut at their seams: the authored skeleton and the surface facts
 * the fit binds (the authored vertices are not kept), the seam split with every level of detail, and the drawn body's
 * bounds basis. The bake (AcBridgeEditor.AcPayloadMeshBake) computes it from mesh.json, lod<N>/mesh.json, lods.json and
 * bones.json; mesh.bin carries it (ADR 0057).
 */
struct FAcCreaturePilotBakedMesh
{
	TArray<FAcRuntimeSkeletalBone> Bones;
	FAcCreaturePilotSurface Surface;
	FAcCreaturePilotSplit Split;
	FAcRuntimeSkeletalBoundsBasis BoundsBasis;
};

/**
 * mesh.bin (`mattekar-payload-mesh-1`, ADR 0057): a little-endian header ("ACPM", the format version, the reader
 * version that baked it, the level count, the offset and size of the shared section, then each level's, coarsest
 * first), the shared section (the authored skeleton and surface facts, LOD rule, seam state, ghosts and cap starts,
 * bounds basis: no level geometry), then one chunk per level, coarsest first. One level reads from the shared section
 * and its own chunk.
 */
namespace AcCreaturePilotMeshBin
{
	/** 2: bone names as a byte length and UTF-8. 4: the fit's surface facts (and the bone map they were measured under)
	 *  in place of the authored mesh. */
	constexpr uint32 FormatVersion = 4;
	constexpr uint32 ReaderVersion = 1;
	/** The file in a payload directory. */
	inline const TCHAR* const FileName = TEXT("mesh.bin");

	/** The bytes of Mesh. */
	void Write(const FAcCreaturePilotBakedMesh& Mesh, TArray<uint8>& OutBytes);
	/** Mesh from Bytes. False with OutError when the bytes are not a mesh.bin of this format and reader version, or any
	 *  count, offset, bone or index in them is out of range; nothing in Out is then meaningful. */
	bool Read(TConstArrayView<uint8> Bytes, FAcCreaturePilotBakedMesh& Out, FString& OutError);
	/** As Read, from the file at Path, section by section. With bCoarsestOnly it reads the header, the shared section and
	 *  the coarsest level's chunk alone (ADR 0057 Far): Out.Split then holds that level as Render with no coarser ones,
	 *  its cap start alone, and the payload's whole LOD rule. */
	bool ReadFile(const FString& Path, bool bCoarsestOnly, FAcCreaturePilotBakedMesh& Out, FString& OutError);
}
