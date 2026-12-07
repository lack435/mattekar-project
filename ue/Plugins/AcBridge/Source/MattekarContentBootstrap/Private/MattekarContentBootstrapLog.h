#pragma once

// The module's one log category, shared by the bootstrap core (MattekarContentBootstrap.cpp,
// which defines it) and the pre-mount identity validation (MattekarContentBootstrapValidation).

#include "Logging/LogMacros.h"

DECLARE_LOG_CATEGORY_EXTERN(LogMattekarContentBootstrap, Log, All);
