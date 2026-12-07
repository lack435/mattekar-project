#include "Util/AcPresentationAssetLoad.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcBiomeDressingDomain.h"
#include "AcTownDecorationAssets.h"
#include "Engine/StaticMesh.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPresentationAssetLoadTest,
	"Mattekar.Rendering.PresentationAssetLoad",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPresentationAssetLoadTest::RunTest(const FString&)
{
	FAcPresentationAssetLoad Load;
	TestFalse(TEXT("unrequested presentation is not ready"), Load.IsComplete());
	const FSoftObjectPath MeshPath(TEXT("/Engine/BasicShapes/Cube.Cube"));
	Load.Request({MeshPath});
	const TSharedPtr<FStreamableHandle> First = Load.Handle;
	if (!TestTrue(TEXT("actual async request is retained"), First.IsValid())) { return false; }
	TestEqual(TEXT("readiness follows async completion"), Load.IsComplete(), First->HasLoadCompleted());
	Load.Request({FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere"))});
	TestTrue(TEXT("repeated ticks do not replace a pending request"), Load.Handle == First);
	First->WaitUntilComplete(10.f);
	TestTrue(TEXT("completed presentation is ready"), Load.IsComplete());
	TestNotNull(TEXT("prepared mesh resolves without a load"), MeshPath.ResolveObject());
	Load.Reset();
	TestFalse(TEXT("identity change releases retained residency"), First->IsActive());
	TestFalse(TEXT("reset allows a new identity to request assets"), Load.IsRequested());
	Load.Request({FSoftObjectPath(TEXT("/Engine/BasicShapes/Sphere.Sphere"))});
	const TSharedPtr<FStreamableHandle> Second = Load.Handle;
	Load.Reset();
	TestFalse(TEXT("cancellation releases the old request"), Second->IsActive());
	// Pre-PIE cancellation cancels tracked in-flight handles across all component/domain owners.
	Load.Request({FSoftObjectPath(TEXT("/Game/AbsentCancelAll1677.AbsentCancelAll1677"))});
	const TSharedPtr<FStreamableHandle> PrePie = Load.Handle;
	FAcPresentationAssetLoad::CancelAllActive();
	if (PrePie.IsValid())
	{
		TestTrue(TEXT("CancelAllActive cancels pending or already-completed tracked handle"),
			PrePie->WasCanceled() || PrePie->HasLoadCompleted());
	}
	Load.Reset();
	// RequestAsyncLoad can fail before producing a handle. This is a terminal
	// fallback, not a retry/flush every tick or an indefinitely pending portal.
	Load.bRequested = true;
	TestTrue(TEXT("null request is terminal"), Load.IsComplete());
	TestNull(TEXT("missing optional presentation resolves to fallback"),
		AcTownDecorationAssets::Resolve<UStaticMesh>(TEXT("/Game/Absent1677.Absent1677")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeDecorationAssetsTest,
	"Mattekar.Biome.DecorationAssets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeDecorationAssetsTest::RunTest(const FString&)
{
	UAcBiomeDressingDomain* Domain = NewObject<UAcBiomeDressingDomain>();
	Domain->bRemasteredOnlyAdmitted = true;
	TestTrue(TEXT("unrelated landblock requires no town ground assets"), Domain->EnsureDecorationReady(0xBA8A));
	TestFalse(TEXT("unrelated landblock does not request town assets"), Domain->TownGroundLoad.IsRequested());
	Domain->EnsureDecorationReady(0xA9B4);
	FlushAsyncLoading();
	TestTrue(TEXT("Holtburg ground dressing is prepared before committing its block"), Domain->EnsureDecorationReady(0xA9B4));
	TestNotNull(TEXT("stone layout is resident"), AcTownDecorationAssets::ObjectPath(
		TEXT("/Game/Mattekar/Rendition/Holtburg/Fixtures/DA_CommonStones")).ResolveObject());
	Domain->DestroyAll();
	TestFalse(TEXT("rebuild cancels the old decoration request"), Domain->TownGroundLoad.IsRequested());
	return true;
}
#endif
