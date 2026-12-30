#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UAcRuntimeContentCacheDomain;
class UStaticMesh;

// The Restored Environment biome species (issue #1682) are retail Setups the Local bound-mesh
// corpus builds at runtime. These are the pieces the biome rendition participant uses to turn
// them into dressing: the Local bindings rows, the material certification, and the mesh pins.

/** One entry of biome_species_bindings.json: how a Restored species draws, or its omission. */
struct FAcBiomeRuntimeSpeciesRow
{
	uint32 SetupId = 0;
	FString LodPolicy;
	bool bCastShadow = false;
	bool bOmitted = false;
};

/** Parse the Local species bindings into rows keyed by species key; false and a reason when the
 *  document is not a v1 bindings document or a row is invalid or duplicated. */
bool AcParseBiomeRuntimeSpeciesBindings(
	const TArray<uint8>& Bytes, TMap<FString, FAcBiomeRuntimeSpeciesRow>& OutRows, FString& OutError);

/** A runtime Setup mesh is certified dressing when every section draws with an opaque, masked or
 *  translucent runtime-content master -- the runtime counterparts of the imported surface masters
 *  the source-bound provider was reviewed with. An additive (emissive) section, or any other
 *  material, is not dressing. On false, OutRejected names the first rejected master. */
bool AcIsCertifiedBiomeRuntimeMesh(const UStaticMesh& Mesh, FString& OutRejected);

/** Pins on runtime bound meshes, released when the last owner drops them. Game thread only. */
class FAcBiomeRuntimeMeshPins
{
public:
	FAcBiomeRuntimeMeshPins(UAcRuntimeContentCacheDomain& InCache, TArray<uint32> InSourceIds);
	~FAcBiomeRuntimeMeshPins();

	UE_NONCOPYABLE(FAcBiomeRuntimeMeshPins);

private:
	TWeakObjectPtr<UAcRuntimeContentCacheDomain> Cache;
	TArray<uint32> SourceIds;
};
