#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "HAL/IConsoleManager.h"

/** ac.Gamepad for one scope of a test, put back as it was, in a native session whatever an earlier test left behind. */
class FScopedGamepadSwitch final
{
public:
	explicit FScopedGamepadSwitch(bool bOn)
		: Variable(*IConsoleManager::Get().FindConsoleVariable(TEXT("ac.Gamepad")))
		, Previous(Variable.GetInt())
	{
		Set(bOn);
		AcGamepad::SetSessionBackend(true);
	}
	~FScopedGamepadSwitch()
	{
		AcGamepad::SetSessionBackend({});
		Variable.SetWithCurrentPriority(Previous);
	}
	void Set(bool bOn) { Variable.SetWithCurrentPriority(bOn ? 1 : 0); }

private:
	IConsoleVariable& Variable;
	int32 Previous = 0;
};

#endif
