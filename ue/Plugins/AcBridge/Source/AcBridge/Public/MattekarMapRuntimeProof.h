#pragma once

#include "CoreMinimal.h"

/** Run the DAT-independent ADR 0026 P2 native parser/renderer proof. */
ACBRIDGE_API bool RunMattekarMapRuntimeProof(FString& OutResult);

/** Prove the Slate tile/ancestor coordinate contract without a retail pack or window. */
ACBRIDGE_API bool RunMattekarMapSurfaceProof(FString& OutResult);
