#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "AcUiModActions.h"
#include "AcUiModDeclarations.h"

/** Tests: a mod "TestMod" that declares Hotkeys is installed while this lives; the real mods' hotkeys come back after. */
struct FScopedAcModActions
{
	explicit FScopedAcModActions(TArray<AcUiModDeclarations::FHotkey> Hotkeys)
	{
		for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
		{
			if (Definition.bModAction)
			{
				Before.Add(Definition);
			}
		}
		AcUiModDeclarations::FDeclaration Declaration;
		Declaration.ModName = TEXT("TestMod");
		Declaration.DisplayName = TEXT("Test Mod");
		Declaration.Hotkeys = MoveTemp(Hotkeys);
		AcInputActionCatalog::SetModActions(AcUiModActions::Build({Declaration}, 23));
	}
	~FScopedAcModActions()
	{
		AcInputActionCatalog::SetModActions(Before);
	}
	UE_NONCOPYABLE(FScopedAcModActions);

private:
	TArray<FAcInputActionDefinition> Before;
};

#endif
