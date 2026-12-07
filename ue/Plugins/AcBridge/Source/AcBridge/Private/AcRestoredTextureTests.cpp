#if WITH_DEV_AUTOMATION_TESTS

#include "AcAssetLibrary.h"
#include "AcRuntimeContentCacheDomain.h"
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "Engine/Texture2D.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRestoredTextureIdentityTest,
	"Mattekar.Assets.RestoredTexture.Identity", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredTextureIdentityTest::RunTest(const FString&)
{
	FMattekarRenditionAssetResolution Resolution;
	Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
	Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Restored;
	Resolution.ExpectedClass = TEXT("/Script/Engine.Texture2D");
	Resolution.ObjectPath = TEXT("/Game/AcAssets/RuntimeRestored/Spell/06001CF9.06001CF9");
	TestTrue(TEXT("Local Restored spell routes to ACTX"), UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, 0x06001CF9, 1));
	TestFalse(TEXT("Item does not alias the spell variant"), UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, 0x06001CF9, 2));
	TestFalse(TEXT("A different DID cannot use this provider"), UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, 0x06001CFA, 1));
	Resolution.ProviderRole = EMattekarRenditionPackRole::Base;
	TestFalse(TEXT("Base cannot impersonate DAT-derived Local"), UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, 0x06001CF9, 1));
	Resolution.ProviderRole = EMattekarRenditionPackRole::Local;
	Resolution.EffectiveRendition = EMattekarRenditionChoiceV1::Classic;
	TestFalse(TEXT("Classic cannot select Restored"), UAcAssetLibrary::IsRuntimeRestoredTexture(Resolution, 0x06001CF9, 1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRestoredTextureSamplingTest,
	"Mattekar.Assets.RestoredTexture.Sampling", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRestoredTextureSamplingTest::RunTest(const FString&)
{
	const FString Archive = FPaths::ConvertRelativePathToFull(FPaths::Combine(
		FPaths::ProjectDir(), TEXT("../tests/runtime_content/fixtures/synthetic.accontent")));
	TStrongObjectPtr<UAcRuntimeContentCacheDomain> Cache(NewObject<UAcRuntimeContentCacheDomain>());
	Cache->InitializeStandalone();
	FString Error;
	if (!TestTrue(TEXT("Fixture archive mounts"), Cache->ConfigureArchive(Archive, 1024 * 1024, Error)))
	{
		AddError(Error);
		Cache->Deinitialize();
		return false;
	}
	// The fixture carries the same pixels at two keys. Both requests share the
	// async pipeline; only their sampling choice differs.
	Cache->RequestRuntimeTexture(0x06000001, 0, true);
	Cache->RequestRuntimeTexture(0x06000001, 0x84000003, false);
	const double Deadline = FPlatformTime::Seconds() + 5.0;
	while (Cache->GetStats().CommitCount < 2 && FPlatformTime::Seconds() < Deadline)
	{
		Cache->Pump();
		FPlatformProcess::SleepNoStats(0.001f);
	}
	UTexture2D* Icon = Cache->FindRuntimeTexture(0x06000001);
	UTexture2D* Particle = Cache->FindRuntimeTexture(0x06000001, 0x84000003);
	if (TestNotNull(TEXT("Icon builds"), Icon) && TestNotNull(TEXT("Particle builds"), Particle))
	{
		TestEqual(TEXT("Icon clamps"), Icon->AddressX.GetValue(), TA_Clamp);
		TestEqual(TEXT("Particle wraps like imported effects"), Particle->AddressX.GetValue(), TA_Wrap);
		TestEqual(TEXT("Icon uses UI sampling"), Icon->LODGroup.GetValue(), TEXTUREGROUP_UI);
		TestEqual(TEXT("Particle retains world sampling"), Particle->Filter.GetValue(), TF_Default);
	}
	Cache->Deinitialize();
	return true;
}

#endif
