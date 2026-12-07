#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"

struct FAcEnvCell;

namespace AcDrudgePassageFit
{
enum class ERampJoin : uint8 { None, First, Last, Frame };
/** The external bend portal which actually meets this profiled straight flight. */
ERampJoin RampJoin(const FAcEnvCell& Bend, const FAcEnvCell& Ramp, bool bHigh,
	TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
void AppendRampJoinMeshes(TArray<FString>& OutNames);
bool IsCandidate(const FAcEnvCell& Cell);
bool NeedsHalfTurn(const FAcEnvCell& Cell);
/** Quarter turn of the passage posts at an outer fork mouth meeting a diagonal, or INDEX_NONE. */
int32 ForkPostQuarter(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
FString Choose(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
TArray<FString> LiningMeshes(const FAcEnvCell& Cell, TFunctionRef<const FAcEnvCell*(uint16)> FindCell);
}
