#pragma once

#include "AcCore/AcClientRuleProfile.h"
#include "HAL/Platform.h"

/**
 * The server rules a developer forces on every session (ac.Native.ForceClassicGdl), so what a rare server leaves out can
 * be seen and captured on any server; null when none is forced, and always in a Shipping build. Any thread.
 */
ACCLIENTNATIVE_API const AcCore::FClientRuleProfile* AcFindForcedClientRules();
