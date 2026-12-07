#include "AcLocalSettingsScope.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInventoryScopeLiveLeaseTest,
	"Mattekar.Settings.InventoryScope.LiveLease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInventoryScopeLiveLeaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString PreviousAccounts =
		FPlatformMisc::GetEnvironmentVariable(TEXT("AC_ACCOUNTS_FILE"));
	const FString PreviousInventoryScope =
		FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INVENTORY_SCOPE"));
	const FString PreviousAccountScope =
		FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_ACCOUNT_SCOPE"));
	const FString Directory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"),
		FString::Printf(TEXT("inventory-scope-%s"), *FGuid::NewGuid().ToString()));
	const FString AccountsPath = FPaths::Combine(Directory, TEXT("accounts.json"));
	IFileManager::Get().MakeDirectory(*Directory, true);
	FPlatformMisc::SetEnvironmentVar(TEXT("AC_ACCOUNTS_FILE"), *AccountsPath);
	// The lease the resolver reads, which is named for this checkout's bridge instance (#4718, #4822).
	const FString LeasePath = AcLocalSettingsScope::ActiveClientLeasePath();
	TestEqual(TEXT("the lease sits beside the accounts file"), FPaths::GetPath(LeasePath), Directory);
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_INVENTORY_SCOPE"), TEXT(""));
	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), TEXT(""));

	const uint32 WriterPid = FPlatformProcess::GetCurrentProcessId();
	const uint32 FirstPlayerGuid = 0x50000016u;
	const uint32 SecondPlayerGuid = 0x50000027u;
	const FString AccountToken = TEXT("v1-22e596130d7052c0");
	const FString LegacyInventoryToken = TEXT("v1-1a4d7416cfb47511");
	const FString Lease = FString::Printf(
		TEXT("{\"host\":\"%s\",\"client_pid\":%u,\"presentation_scopes\":")
		TEXT("{\"MATTEKAR_ACCOUNT_SCOPE\":\"%s\",")
		TEXT("\"MATTEKAR_INVENTORY_SCOPE\":\"%s\"}}"),
		*FString(FPlatformProcess::ComputerName()), WriterPid,
		*AccountToken, *LegacyInventoryToken);
	TestTrue(TEXT("write live-client lease"), FFileHelper::SaveStringToFile(Lease, *LeasePath));

	const FAcLocalInventoryScope Matching =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, FirstPlayerGuid);
	TestTrue(TEXT("matching live writer is writable"), Matching.bWritable);
	TestEqual(TEXT("matching live writer gets the authoritative character token"),
		Matching.Token, AcLocalSettingsScope::DeriveInventoryCharacterScope(
			AccountToken, FirstPlayerGuid));
	TestTrue(TEXT("authoritative character token is an opaque v2 token"),
		Matching.Token.StartsWith(TEXT("v2-")));
	const FAcLocalInventoryScope Switched =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, SecondPlayerGuid);
	TestTrue(TEXT("a switched character remains writable"), Switched.bWritable);
	TestNotEqual(TEXT("different authoritative characters get distinct scopes"),
		Switched.Token, Matching.Token);
	const FAcLocalInventoryScope PreWorld =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, 0u);
	TestFalse(TEXT("pre-world identity is never writable"), PreWorld.bWritable);

	const FAcLocalInventoryScope Different =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid + 1u, FirstPlayerGuid);
	TestFalse(TEXT("a live lease cannot scope a different writer"), Different.bWritable);
	TestTrue(TEXT("mismatch diagnostic is actionable"),
		Different.Diagnostic.Contains(TEXT("different running client")));

	FPlatformMisc::SetEnvironmentVar(TEXT("MATTEKAR_ACCOUNT_SCOPE"), *AccountToken);
	TestTrue(TEXT("write incomplete lease"), FFileHelper::SaveStringToFile(
		TEXT("{\"host\":\"local\",\"client_pid\":null}"), *LeasePath));
	const FAcLocalInventoryScope Incomplete =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, FirstPlayerGuid);
	TestTrue(TEXT("incomplete lease falls back to achost environment"),
		Incomplete.bWritable);
	TestEqual(TEXT("incomplete lease environment token"), Incomplete.Token, Matching.Token);

	const FString ForeignLease = FString::Printf(
		TEXT("{\"host\":\"another-host\",\"client_pid\":%u,\"presentation_scopes\":")
		TEXT("{\"MATTEKAR_ACCOUNT_SCOPE\":\"v1-ffffffffffffffff\",")
		TEXT("\"MATTEKAR_INVENTORY_SCOPE\":\"v1-eeeeeeeeeeeeeeee\"}}"), WriterPid);
	TestTrue(TEXT("write foreign-host lease"),
		FFileHelper::SaveStringToFile(ForeignLease, *LeasePath));
	const FAcLocalInventoryScope Foreign =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, FirstPlayerGuid);
	TestTrue(TEXT("foreign-host lease falls back to achost environment"), Foreign.bWritable);
	TestEqual(TEXT("foreign-host lease cannot override local token"), Foreign.Token, Matching.Token);

	IFileManager::Get().Delete(*LeasePath, false, true);
	const FAcLocalInventoryScope Environment =
		AcLocalSettingsScope::ResolveInventoryScope(WriterPid, FirstPlayerGuid);
	TestTrue(TEXT("achost environment remains supported without an MCP lease"),
		Environment.bWritable);
	TestEqual(TEXT("environment fallback token"), Environment.Token, Matching.Token);
	TestFalse(TEXT("account scope prefix is case-sensitive"),
		AcLocalSettingsScope::IsValidV1Token(TEXT("V1-22e596130d7052c0")));
	TestFalse(TEXT("legacy v1 inventory tokens are no longer production-valid"),
		AcLocalSettingsScope::IsValidInventoryToken(LegacyInventoryToken));

	FPlatformMisc::SetEnvironmentVar(TEXT("AC_ACCOUNTS_FILE"), *PreviousAccounts);
	FPlatformMisc::SetEnvironmentVar(
		TEXT("MATTEKAR_INVENTORY_SCOPE"), *PreviousInventoryScope);
	FPlatformMisc::SetEnvironmentVar(
		TEXT("MATTEKAR_ACCOUNT_SCOPE"), *PreviousAccountScope);
	IFileManager::Get().DeleteDirectory(*Directory, false, true);
	return true;
}

#endif
