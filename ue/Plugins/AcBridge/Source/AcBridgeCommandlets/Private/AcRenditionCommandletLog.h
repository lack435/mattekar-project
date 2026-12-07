#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

// Log category for the Rendition P1D commandlet/automation diagnostics that
// previously used the engine-global LogTemp. Defined once in
// AcBridgeCommandletsModule.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogAcRenditionCommandlet, Log, All);
