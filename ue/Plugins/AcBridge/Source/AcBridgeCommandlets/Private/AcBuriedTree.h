#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcBuriedTree.generated.h"

class UStaticMesh;

/** Finish authored tree LODs in the editor, before they are saved. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcBuriedTree final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** The reference cone is specified by its diameter at grade and the depth of its tip. */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static bool TaperRoots(UStaticMesh* Mesh, float DiameterCm, float DepthCm, bool bKeepRootToes = false);
};
