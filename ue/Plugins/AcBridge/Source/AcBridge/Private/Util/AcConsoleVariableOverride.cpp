#include "Util/AcConsoleVariableOverride.h"

#include "Math/UnrealMathUtility.h"

bool FAcConsoleVariableOverride::Apply(const TCHAR* Name, const FString& Value)
{
	IConsoleVariable* Found = IConsoleManager::Get().FindConsoleVariable(Name);
	if (!Found)
	{
		return false;
	}
	if (Variable != Found)
	{
		Restore();
		Variable = Found;
		OriginalValue = Variable->GetString();
		OriginalSetBy = static_cast<uint32>(Variable->GetFlags()) & static_cast<uint32>(ECVF_SetByMask);
		SetBy = static_cast<EConsoleVariableFlags>(FMath::Max(OriginalSetBy, static_cast<uint32>(ECVF_SetByConsole)));
	}
	Set(Value);
	return true;
}

void FAcConsoleVariableOverride::Set(const FString& Value) const
{
	if (Variable)
	{
		Variable->Set(*Value, SetBy);
	}
}

void FAcConsoleVariableOverride::Restore()
{
	if (!Variable)
	{
		return;
	}
	// When the override raised the priority, its history entry is the only one at SetBy: unset it so the variable
	// falls back to the original entry and no stale console entry is left behind.
	const uint32 SetByMask = static_cast<uint32>(ECVF_SetByMask);
	if (OriginalSetBy < static_cast<uint32>(SetBy))
	{
		Variable->Unset(SetBy);
		// The engine unsets a scalability group without running its callbacks, and those callbacks are what
		// apply the group's levels to its dependent variables, so run them as a normal set would.
		if (static_cast<uint32>(Variable->GetFlags()) & static_cast<uint32>(ECVF_ScalabilityGroup))
		{
			Variable->OnChangedDelegate().Broadcast(Variable);
		}
	}
	// Same priority as before, or a variable without history (a delegated variable ignores Unset): set the
	// original value back at SetBy and restore who set it.
	if ((static_cast<uint32>(Variable->GetFlags()) & SetByMask) == static_cast<uint32>(SetBy))
	{
		Variable->Set(*OriginalValue, SetBy);
		Variable->SetFlags(static_cast<EConsoleVariableFlags>(
			(static_cast<uint32>(Variable->GetFlags()) & ~SetByMask) | OriginalSetBy));
	}
	Variable = nullptr;
}
