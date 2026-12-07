#pragma once

#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FAcEnvCell;

namespace AcRiverstonePassageFit
{
uint64 Signature(const FAcEnvCell& Cell);
FName Choose(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
