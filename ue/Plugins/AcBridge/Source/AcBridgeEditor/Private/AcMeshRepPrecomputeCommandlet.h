#pragma once

#include "Commandlets/Commandlet.h"

#include "AcMeshRepPrecomputeCommandlet.generated.h"

/**
 * Precompute the shipped mesh-representation cache (issue #1182, ADR 0041 s4): distance fields
 * and Lumen cards for every runtime static mesh and terrain landblock, written as the same
 * .mkrep files the runtime's disk cache reads, under the same hashes.
 *
 *   -run=AcBridgeEditor.AcMeshRepPrecompute [-Out=<dir>] [-Source=<dir>] [-Classes=setup,envcell,particle,terrain]
 *       [-TerrainStride=N] [-TerrainBlocks=A9B4,A9B3] [-MaxItems=N]
 *
 * -TerrainBlocks builds only those landblocks, one at a time, and logs each one's time.
 * -Source names a folder with the three prop corpora instead of the installed Local set's (a world
 * set's bake exports its own).
 * -Out defaults to the shipped-tier directory (Content/Mattekar/Rendition/MeshRepCache). Without
 * -Classes the three prop corpora are walked and terrain is not: the ship decision (ADR 0041 s4)
 * is props only, so terrain must be asked for by name. -TerrainStride walks every Nth landblock
 * and -MaxItems caps each class: both are for a size projection or a smoke run, not for a
 * shippable output, and any such run (a -Classes or -MaxItems selection) must name an -Out that
 * is not the shipped-tier directory. Logs one AC_MESHREP_PRECOMPUTE line per class and a
 * PASS/FAIL total; the exit code is 0 only when every walked class produced its files, and only
 * a passing shippable run leaves the version marker (meshrep_tier_version.txt) the staging tools
 * require.
 */
UCLASS()
class UAcMeshRepPrecomputeCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
