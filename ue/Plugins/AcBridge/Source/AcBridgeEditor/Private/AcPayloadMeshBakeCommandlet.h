#pragma once

#include "Commandlets/Commandlet.h"

#include "AcPayloadMeshBakeCommandlet.generated.h"

/**
 * Bakes an authored creature payload's runtime mesh (ADR 0057): mesh.json, lod<N>/mesh.json, lods.json and bones.json
 * read and cut at their seams by the runtime's own code, written as mesh.bin beside them, so the game reads the mesh
 * without parsing JSON or splitting seams.
 *
 *   -run=AcBridgeEditor.AcPayloadMeshBake -Directory=<payload directory>
 *   -run=AcBridgeEditor.AcPayloadMeshBake -DirectoryList=<file of directories, one per line>
 *
 * tools/creature_pilot records the hashes (workflow bake-mesh).
 */
UCLASS()
class UAcPayloadMeshBakeCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	int32 Main(const FString& Params) override;
};
