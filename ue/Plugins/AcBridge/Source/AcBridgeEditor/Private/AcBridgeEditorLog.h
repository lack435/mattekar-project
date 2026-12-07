#pragma once

#include "CoreMinimal.h"
#include "Logging/LogMacros.h"

// General editor-module log category for the cook-free content generators and
// runtime-cache proofs (font/settings/meshrep generation, archive/cache/skeletal
// proofs). These previously logged under the engine-global LogTemp; routing them
// here lets their verbosity be tuned without touching unrelated engine output.
// The automation harness keeps its own LogAcBridgeHarness (AcBridgeEditorModuleInternal.h).
// Defined once in AcBridgeEditorModuleInternal.cpp.
DECLARE_LOG_CATEGORY_EXTERN(LogAcBridgeEditor, Log, All);
