#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcArchitectureLightingLibrary.generated.h"

class UStaticMesh;

/** The shared save-time winding rule, exposed to the Python importers. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcArchitectureLightingLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Empty for valid or out-of-scope meshes; otherwise the reason the import must fail. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static FString CheckDungeonMeshWinding(const UStaticMesh* Mesh);
};
