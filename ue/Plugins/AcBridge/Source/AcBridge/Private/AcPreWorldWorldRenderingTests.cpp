#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldScreenTestFixture.h"
#include "AcCoveredWorldRendering.h"
#include "AcPreWorldDomain.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldCoveredWorldTest,
	"Mattekar.UI.PreWorld.CoveredWorldRendering",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldCoveredWorldTest::RunTest(const FString&)
{
	AcPreWorldScreenTests::ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Fixture;
	UGameViewportClient* Viewport = Fixture.World->GetGameViewport();
	UAcPreWorldDomain* Domain = NewObject<UAcPreWorldDomain>(Fixture.World);
	Domain->Model = NewObject<UAcPreWorldModel>(Domain);
	Domain->Screen = AcPreWorldScreenTests::MakeScreen(*this, Fixture);
	if (!Domain->Screen)
	{
		return false;
	}
	Domain->Screen->SetPreWorldDomain(Domain);
	AcPreWorldScreenTests::PublishRoster(*Domain->Model);
	Domain->EnsureScreen();
	TestTrue(TEXT("the roster skips the covered world"), Viewport->bDisableWorldRendering);
	AcPreWorldScreenTests::OpenCreation(*Domain->Model);
	Domain->EnsureScreen();
	TestTrue(TEXT("the creator keeps the main view paused"), Viewport->bDisableWorldRendering);
	Domain->OnBridgeLost();
	TestTrue(TEXT("the reconnect screen still covers the world"), Viewport->bDisableWorldRendering);
	Domain->TeardownScreen();
	TestFalse(TEXT("removing the screen restores rendering"), Viewport->bDisableWorldRendering);

	// Either release order must keep the remaining cover's claim alive.
	for (const bool bReleasePreWorldFirst : {false, true})
	{
		FAcCoveredWorldRendering Portal;
		Portal.SetViewport(Viewport);
		Domain->Screen = AcPreWorldScreenTests::MakeScreen(*this, Fixture);
		Domain->EnsureScreen();
		if (bReleasePreWorldFirst)
		{
			Domain->TeardownScreen();
			TestTrue(TEXT("portal survives removal of pre-world cover"), Viewport->bDisableWorldRendering);
			Portal.SetViewport(nullptr);
		}
		else
		{
			Portal.SetViewport(nullptr);
			TestTrue(TEXT("pre-world survives removal of portal cover"), Viewport->bDisableWorldRendering);
			Domain->Deinitialize();
		}
		TestFalse(TEXT("the final cover restores rendering"), Viewport->bDisableWorldRendering);
	}

	Viewport->bDisableWorldRendering = true;
	{
		FAcCoveredWorldRendering Cover;
		Cover.SetViewport(Viewport);
	}
	TestTrue(TEXT("a pre-existing disable is preserved"), Viewport->bDisableWorldRendering);
	Viewport->bDisableWorldRendering = false;
	{
		FAcCoveredWorldRendering Cover;
		Cover.SetViewport(Viewport);
		UGameViewportClient* Replacement = NewObject<UGameViewportClient>(GEngine);
		Cover.SetViewport(Replacement);
		TestFalse(TEXT("viewport replacement releases the old view"), Viewport->bDisableWorldRendering);
		TestTrue(TEXT("viewport replacement pauses the new view"), Replacement->bDisableWorldRendering);
		Cover.SetViewport(Viewport);
		TestFalse(TEXT("the replaced view is restored"), Replacement->bDisableWorldRendering);
	}
	TestFalse(TEXT("claim destruction restores rendering"), Viewport->bDisableWorldRendering);
	return true;
}

#endif
