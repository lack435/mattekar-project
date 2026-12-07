#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcAuthoredMeshCollisionLibrary.generated.h"

class UStaticMesh;

/** The authored-mesh collision rule (AcAuthoredMeshCollision), for the Python importers and fixers. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcAuthoredMeshCollisionLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The LOD the mesh should cook its camera body from (#3510); 0 for no mesh. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static int32 GetWantedCollisionLod(const UStaticMesh* Mesh);
};
