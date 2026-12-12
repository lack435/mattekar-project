#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcItemReplacement.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

// Registrations are tracked; their optional, pinned payloads are fetched separately. A malformed present file
// still reaches the test and fails normally. Release preflight checks the complete payload manifest separately.
inline bool HasAcItemTestPayload(FAutomationTestBase& Test, uint32 SetupId)
{
	const FString Directory = AcItemReplacement::FindPayload(SetupId);
	if (!Test.TestFalse(TEXT("the test item is registered"), Directory.IsEmpty()))
	{
		return false;
	}
	const FString Mesh = FPaths::Combine(Directory, TEXT("mesh.json"));
	if (!FPaths::FileExists(Mesh))
	{
		Test.AddWarning(TEXT("Skipped: optional item payload ") + Mesh +
			TEXT(" is missing; run py -m tools.items.fetch_payloads"));
		return false;
	}
	return true;
}

#endif
