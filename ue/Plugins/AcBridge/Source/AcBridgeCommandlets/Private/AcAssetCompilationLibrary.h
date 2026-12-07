#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcAssetCompilationLibrary.generated.h"

/** Editor-only waits on asynchronous asset work that Unreal Python cannot reach. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcAssetCompilationLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Block until every pending shader map, static mesh and texture build has finished.
	 * A scene capture taken before a freshly loaded mesh or material is ready renders
	 * nothing, and a script blocking the game thread never lets that work complete.
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "Mattekar|Assets")
	static void FinishPendingCompilation();
};
