#pragma once

#include "Containers/UnrealString.h"

#include <optional>

namespace AcCore { struct FCreateObject; }

/** What the log says of a selected world object after its id, so that a report of a misplaced or wrong-looking one can
 *  be checked (#10641). Logs leave the machine with reports: a player gets no details, and a name that can hold a
 *  player's (a corpse, a pet, housing, anything called somebody's) is withheld. */
FString AcDescribeNativeSelection(const AcCore::FCreateObject& Object, std::optional<float> TerrainHeight);
