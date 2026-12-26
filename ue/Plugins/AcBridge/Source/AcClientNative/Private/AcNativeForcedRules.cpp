#include "AcNativeForcedRules.h"

#include "HAL/IConsoleManager.h"

#if !UE_BUILD_SHIPPING
static TAutoConsoleVariable<bool> CVarForceClassicGdl(TEXT("ac.Native.ForceClassicGdl"), false,
	TEXT("Treat every server as Classic GDL (Classic Dereth 1.17): leaves out what that server has no support for. ")
	TEXT("For captures and tests; reopen a window to see it change."));
#endif

const AcCore::FClientRuleProfile* AcFindForcedClientRules()
{
#if !UE_BUILD_SHIPPING
	return CVarForceClassicGdl.GetValueOnAnyThread() ? &AcCore::ClassicGdlClientRules : nullptr;
#else
	return nullptr;
#endif
}
