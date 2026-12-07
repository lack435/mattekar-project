#include "AcCharacterPreviewStage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterPreviewShowFlagsSurviveReregisterTest,
	"Mattekar.UI.PreWorld.PreviewShowFlagsSurviveReregister",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A global component re-register (a scalability or custom-depth change) runs UpdateShowFlags on every capture,
// which copies the archetype's flags back: the stage's must come back off, or the world's sun, sky light and
// eye adaptation light the doll near white (#7463).
bool FAcCharacterPreviewShowFlagsSurviveReregisterTest::RunTest(const FString&)
{
	TStrongObjectPtr<USceneCaptureComponent2D> Capture(NewObject<USceneCaptureComponent2D>(GetTransientPackage()));
	AcCharacterPreview::ConfigureCapture(*Capture);
	// UpdateShowFlags is protected; re-setting the settings runs it the way OnRegister does.
	const TArray<FEngineShowFlagsSetting> Settings = Capture->GetShowFlagSettings();
	Capture->SetShowFlagSettings(Settings);
	TestFalse(TEXT("directional lights stay off"), static_cast<bool>(Capture->ShowFlags.DirectionalLights));
	TestFalse(TEXT("sky lighting stays off"), static_cast<bool>(Capture->ShowFlags.SkyLighting));
	TestFalse(TEXT("eye adaptation stays off"), static_cast<bool>(Capture->ShowFlags.EyeAdaptation));
	TestFalse(TEXT("atmosphere stays off"), static_cast<bool>(Capture->ShowFlags.Atmosphere));
	TestFalse(TEXT("fog stays off"), static_cast<bool>(Capture->ShowFlags.Fog));
	TestFalse(TEXT("temporal AA stays off"), static_cast<bool>(Capture->ShowFlags.TemporalAA));
	TestTrue(TEXT("lighting itself stays on"), static_cast<bool>(Capture->ShowFlags.Lighting));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCharacterPreviewFigureLitByStageAloneTest,
	"Mattekar.UI.PreWorld.PreviewFigureLitByStageAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Shipping build cannot turn DirectionalLights off, so the figure keeps the world's lights off by channel.
bool FAcCharacterPreviewFigureLitByStageAloneTest::RunTest(const FString&)
{
	TStrongObjectPtr<AActor> Figure(NewObject<AActor>(GetTransientPackage()));
	UStaticMeshComponent* Body = NewObject<UStaticMeshComponent>(Figure.Get());
	UStaticMeshComponent* Armour = NewObject<UStaticMeshComponent>(Figure.Get());
	Armour->SetLightingChannels(true, true, true);
	AcCharacterPreview::LightByStageAlone(*Figure);
	for (const UStaticMeshComponent* Part : {Body, Armour})
	{
		TestFalse(TEXT("the world's channel 0 lights miss the figure"), static_cast<bool>(Part->LightingChannels.bChannel0));
		TestFalse(TEXT("channel 1 lights miss the figure"), static_cast<bool>(Part->LightingChannels.bChannel1));
		TestTrue(TEXT("the stage's channel lights it"), static_cast<bool>(Part->LightingChannels.bChannel2));
	}
	return true;
}
#endif
