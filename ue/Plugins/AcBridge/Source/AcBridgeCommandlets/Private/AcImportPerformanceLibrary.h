#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "AcImportPerformanceLibrary.generated.h"

/** Helpers for high-volume unattended asset imports. */
UCLASS()
class ACBRIDGECOMMANDLETS_API UAcImportPerformanceLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Save dirty content packages below PackagePathPrefix with Unreal's experimental concurrent
	 * serializer. Work is bounded to BatchSize packages so a large import cannot create every save
	 * context at once. Empty packages and dirty packages outside the prefix remain unsaved. This is
	 * restricted to unattended commandlets, and callers must explicitly choose a batch size.
	 */
	UFUNCTION(BlueprintCallable, Category = "Mattekar|Import")
	static bool SaveDirtyContentPackagesConcurrent(const FString& PackagePathPrefix,
		int32 BatchSize);
};
