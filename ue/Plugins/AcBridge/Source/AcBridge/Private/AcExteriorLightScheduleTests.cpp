#include "AcExteriorLightSchedule.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcGroundWindow.h"
#include "Components/PointLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcExteriorLightScheduleTest,
	"Mattekar.Lighting.ExteriorLightSchedule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcExteriorLightScheduleTest::RunTest(const FString&)
{
	using namespace AcExteriorLightSchedule;
	constexpr float Start = 0.2f;
	constexpr float End = 0.45f;

	// Day is dark and full night is lit for every lamp, wherever it falls in the window.
	for (const float Lamp : {0.0f, 0.5f, 1.0f})
	{
		TestEqual(TEXT("dark at midday"), LitFraction(0.0f, Lamp, Start, End), 0.0f);
		TestEqual(TEXT("lit at authored night"), LitFraction(1.0f, Lamp, Start, End), 1.0f);
	}
	// Inside the window the early lamps are lit while the late ones are still dark.
	TestEqual(TEXT("first lamp lit mid-dusk"), LitFraction(0.35f, 0.0f, Start, End), 1.0f);
	TestEqual(TEXT("last lamp dark mid-dusk"), LitFraction(0.35f, 1.0f, Start, End), 0.0f);
	// One lamp fades rather than snapping, and never leaves [0, 1].
	float Previous = 0.0f;
	for (int32 Step = 0; Step <= 100; ++Step)
	{
		const float Lit = LitFraction(Step / 100.0f, 0.5f, Start, End);
		TestTrue(TEXT("fade is monotonic"), Lit >= Previous);
		Previous = Lit;
	}
	const float Midway = LitFraction(Start + (End - Start) * 0.5f + 0.02f, 0.5f, Start, End);
	TestTrue(TEXT("a lamp passes through a partial fade"), Midway > 0.0f && Midway < 1.0f);

	// A lamp keeps its moment across restreams; a street spreads across the window.
	TestEqual(TEXT("same metre, same moment"), DuskFraction(FVector(123456.0, -98765.0, 1200.0)),
		DuskFraction(FVector(123456.0 + 20.0, -98765.0 - 20.0, 1200.0)));
	float Earliest = 1.0f;
	float Latest = 0.0f;
	for (int32 Lamp = 0; Lamp < 24; ++Lamp)
	{
		const float Fraction = DuskFraction(FVector(Lamp * 1500.0, 4000.0, 900.0));
		TestTrue(TEXT("fraction in range"), Fraction >= 0.0f && Fraction <= 1.0f);
		Earliest = FMath::Min(Earliest, Fraction);
		Latest = FMath::Max(Latest, Fraction);
	}
	TestTrue(TEXT("a street of lamps lights over most of the window"), Latest - Earliest > 0.6f);

	// Only outdoor flame-coloured lights follow the schedule.
	const FLinearColor Flame(1.0f, 0.8f, 0.5f);
	TestTrue(TEXT("outdoor flame follows"), Follows(true, Flame, 0x020001EB));
	TestFalse(TEXT("interior flame keeps its light by day"), Follows(false, Flame, 0x020001EB));
	TestFalse(TEXT("portal and Life Stone colours stay lit"), Follows(true, FLinearColor(0.5f, 0.6f, 1.0f), 0));
	TestFalse(TEXT("white light is not a flame"), Follows(true, FLinearColor::White, 0));
	TestFalse(TEXT("the pillar guardian is a continuous beacon"), Follows(true, Flame, 0x0200039C));
	TestTrue(TEXT("the beacon exemption is exact"), Follows(true, Flame, 0x0200039B));
	// Stone braziers are shrine fires, burning by day beside magical ones that never follow (#4044).
	const FLinearColor BrazierFlame(1.0f, 150.0f / 255.0f, 100.0f / 255.0f);
	TestFalse(TEXT("an outdoor stone brazier burns by day"), Follows(true, BrazierFlame, 0x02000627));
	TestFalse(TEXT("the Academy stone brazier burns by day"), Follows(true, BrazierFlame, 0x02000285));
	TestTrue(TEXT("the fort brazier stays on the lamp schedule"), Follows(true, BrazierFlame, 0x0200034C));

	UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false);
	if (!TestNotNull(TEXT("Preview world"), World)) { return false; }
	AActor* Lamp = World->SpawnActor<AActor>();

	TestFalse(TEXT("no tagged light, no schedule"), OwnsScheduledLight(*Lamp));
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Lamp);
	Light->ComponentTags.Add(LightTag);
	Light->RegisterComponent();
	TestTrue(TEXT("tagged light puts its owner on the schedule"), OwnsScheduledLight(*Lamp));

	// Classic keeps retail's always-lit fixtures unless the cvar forces the schedule.
	IConsoleVariable* Mode = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.ExteriorLightsByNight"));
	if (!TestNotNull(TEXT("mode cvar"), Mode)) { World->DestroyWorld(false); return false; }
	const int32 Saved = Mode->GetInt();
	Mode->Set(-1, ECVF_SetByConsole);
	TestFalse(TEXT("Classic follows retail"), IsEnabled(0));
	TestTrue(TEXT("Restored follows the schedule"), IsEnabled(1));
	TestTrue(TEXT("Remastered follows the schedule"), IsEnabled(2));
	TestEqual(TEXT("off means lit"), CurrentLitFraction(1.0f, 0), 1.0f);
	// A character scene's hour is before dusk, and its lamps burn all the same (#9551).
	const AcGroundWindow::FScenePlace Place{0xDA55};
	AcGroundWindow::SetScene(1, MakeArrayView(&Place, 1));
	TestEqual(TEXT("a character scene's lamps are lit"), CurrentLitFraction(1.0f, 2), 1.0f);
	AcGroundWindow::ClearScene();
	TestTrue(TEXT("and the world's follow the schedule again"), IsEnabled(2));
	Mode->Set(0, ECVF_SetByConsole);
	TestFalse(TEXT("0 forces retail"), IsEnabled(2));
	Mode->Set(1, ECVF_SetByConsole);
	TestTrue(TEXT("1 forces the schedule"), IsEnabled(0));
	Mode->Set(Saved, ECVF_SetByConsole);

	World->DestroyWorld(false);
	return true;
}
#endif
