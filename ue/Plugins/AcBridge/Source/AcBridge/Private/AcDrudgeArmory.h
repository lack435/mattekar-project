#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"

struct FAcEnvCell;

namespace AcDrudgeArmory
{
bool IsCandidate(const FAcEnvCell& Cell);
TArray<FString> Meshes(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
