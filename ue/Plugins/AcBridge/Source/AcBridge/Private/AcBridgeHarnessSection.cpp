#include "AcBridgeHarnessSection.h"

#include "HAL/PlatformMisc.h"

FString AcBridgeHarnessSection::GetOverride()
{
#if WITH_EDITOR
	return FPlatformMisc::GetEnvironmentVariable(TEXT("AC_BRIDGE_TEST_SECTION"));
#else
	return FString();
#endif
}
