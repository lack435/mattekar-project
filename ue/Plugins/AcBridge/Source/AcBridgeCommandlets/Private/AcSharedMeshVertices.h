#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcSharedMeshVertices.generated.h"

class UStaticMesh;

/**
 * Issue #9560: triangles of an authored mesh that meet with one normal and one color share their vertices.
 *
 * Several art recipes give each triangle a UV chart of its own so that MikkTSpace yields a valid tangent on every
 * sliver. The importer keeps those UVs and tangents, no two triangles agree on them, and the mesh holds three vertices
 * a triangle: the Gharu'ndim smithy took 117 MB, 40 ms or more to upload in one frame. Such a chart carries no layout.
 *
 * ShareVertices works on the finishes that read neither UVs nor tangents (they project by position, with a world-space
 * normal), and only where the charts are private. It gives a corner the tangent its normal implies; a triangle whose
 * shading that would turn keeps its own, as rounded stone does. It replaces the charts
 * with a continuous metric projection, one unit a metre, for the weather stage's breakup: along the triangle's dominant
 * axis on a porous finish, whose wet plaster shows it, else along one slant. Positions, triangles, normals and colors do
 * not change; a further UV channel no finish reads is dropped too. A finish that reads UVs or tangents is left alone.
 *
 * A mesh with nothing to share that way still has its bytewise equal vertices merged (AcEqualMeshVertices).
 */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcSharedMeshVertices final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Share Mesh's vertices and rebuild it when anything changed; returns what changed, empty when nothing did.
	 * Works on a level only when one of its finishes has private charts.
	 * Run it after the levels are set (set_lods resets LOD0's build settings) and before the save.
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static FString ShareVertices(UStaticMesh* Mesh);

	/**
	 * Drop the lightmap UV channel UE generates by default: static lighting is off, so nothing samples it. A mesh whose
	 * finish reads that channel keeps it. Returns whether the settings changed; the next build applies them.
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static bool ClearLightmapChannel(UStaticMesh* Mesh);
};
