#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

class UStaticMesh;

/**
 * Issue #4995: a saved authored mesh under /Game/Mattekar/Rendition builds standard (8-bit) tangents. High-precision
 * tangents double the tangent stream (16 bytes a vertex instead of 8) for an angular error of about a quarter of a
 * degree that normal-mapped bark, leaves and stone do not show; the temperate trees carried them because #1204 used the
 * flag to force a full rebuild and later importers copied it, about 47 MB of video memory at Shoushi. A mesh that does
 * need them (a large glossy surface where the quantisation would band) says so with the package metadata tag
 * MetadataTag on the mesh, its value the reason: `unreal.EditorAssetLibrary.set_metadata_tag(mesh, tag, reason)`.
 */
namespace AcAuthoredMeshTangents
{
	/** The opt-out tag; its value is why the mesh needs high-precision tangents. */
	extern const FName MetadataTag;
	/** Empty when every LOD builds standard tangents or the mesh carries the opt-out tag; otherwise why not. */
	FString Check(UStaticMesh& Mesh);
}
