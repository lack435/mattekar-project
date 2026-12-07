#pragma once

#include "CoreMinimal.h"

// Shared log category for the UAcBridgeInput implementation, split across the
// AcBridgeInput*.cpp units. Defined once (DEFINE_LOG_CATEGORY) in AcBridgeInput.cpp;
// declared here so every partial-implementation unit can log to the same category.
// (Was a file-local DEFINE_LOG_CATEGORY_STATIC while the class lived in one file.)
DECLARE_LOG_CATEGORY_EXTERN(LogAcBridgeInput, Log, All);
