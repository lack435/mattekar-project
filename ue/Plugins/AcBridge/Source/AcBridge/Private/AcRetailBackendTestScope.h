#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

/**
 * Pins the retail backend (ac.NativeBackend 0) for its scope. The bridge subsystem picks its backend as its world
 * initialises, and #7182 made native the editor's default, so a test world made inside this scope gets the retail
 * input and reader its fixture asserts against (#7202, #7211). A test that wants the native path binds a lobby itself.
 */
struct FAcRetailBackendTestScope
{
	FAcRetailBackendTestScope()
	{
		if (Variable)
		{
			SavedValue = Variable->GetString();
			SavedFlags = Variable->GetFlags();
			Variable->Set(0, ECVF_SetByConsole);
		}
	}

	~FAcRetailBackendTestScope()
	{
		// A world made in this scope named the running session's backend, which would leave the pad off in later tests.
		AcGamepad::SetSessionBackend({});
		if (!Variable)
		{
			return;
		}
		// Writing the saved value back at console priority would leave a console layer the toolbar's own
		// choice could not replace; drop the layer unless the console had set it before.
		if ((SavedFlags & ECVF_SetByMask) == ECVF_SetByConsole)
		{
			Variable->Set(*SavedValue, ECVF_SetByConsole);
		}
		else
		{
			Variable->Unset(ECVF_SetByConsole);
		}
	}

	FAcRetailBackendTestScope(const FAcRetailBackendTestScope&) = delete;
	FAcRetailBackendTestScope& operator=(const FAcRetailBackendTestScope&) = delete;

private:
	IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.NativeBackend"));
	FString SavedValue;
	EConsoleVariableFlags SavedFlags = ECVF_Default;
};

/** A bare game world on the retail backend, for a test that asserts against the bridge path. */
inline UWorld* CreateRetailBackendTestWorld()
{
	const FAcRetailBackendTestScope RetailBackend;
	return UWorld::CreateWorld(EWorldType::Game, false);
}

#endif // WITH_DEV_AUTOMATION_TESTS
