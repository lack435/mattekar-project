#include "AcSpellStudio.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellStudioOptionsTest,
	"AcBridge.SpellEffects.StudioOptions", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellStudioOptionsTest::RunTest(const FString& Parameters)
{
	AcSpellStudio::FOptions Options;
	Options.DistanceCm = 1500.0;
	Options.SpeedCmPerSecond = 1500.0;
	Options.ImpactSeconds = 1.0;
	Options.Frames = 4;
	// The frames run evenly from launch and the last one is the end of the impact.
	TestEqual(TEXT("the first frame is a quarter of the way"), AcSpellStudio::GetFrameSeconds(Options, 0), 0.5);
	TestEqual(TEXT("the last frame ends the impact"), AcSpellStudio::GetFrameSeconds(Options, 3), 2.0);

	// A short, fast flight: the last frame lands between fixed steps but past the strike, and must simulate through it.
	AcSpellStudio::FOptions Short = Options;
	Short.DistanceCm = 200.0;
	Short.SpeedCmPerSecond = 10000.0;
	Short.ImpactSeconds = 0.001;
	Short.Frames = 1;
	TestTrue(TEXT("a frame past the strike simulates through it"),
		AcSpellStudio::GetSimulatedSeconds(Short, 0) >= Short.DistanceCm / Short.SpeedCmPerSecond);
	TestTrue(TEXT("a frame on a step takes no extra step"),
		FMath::IsNearlyEqual(AcSpellStudio::GetSimulatedSeconds(Options, 3), 2.0, 1.0e-9));

	FString Error;
	Options.Look = TEXT("no such look");
	TestFalse(TEXT("an unknown look is refused"), AcSpellStudio::Validate(Options, Error));
	const TArray<FString> Looks = AcSpellStudio::GetLookNames();
	if (Looks.IsEmpty())
	{
		return true;
	}
	Options.Look = Looks[0];
	TestTrue(TEXT("a look the table names passes"), AcSpellStudio::Validate(Options, Error));
	Options.Levels = {0.0f, 1.5f};
	TestFalse(TEXT("a level past 1 is refused"), AcSpellStudio::Validate(Options, Error));
	Options.Levels = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
	TestFalse(TEXT("more than four rows are refused"), AcSpellStudio::Validate(Options, Error));
	Options.Levels.Reset();
	Options.Zoom = 20.0;
	TestFalse(TEXT("a zoom past 10 is refused"), AcSpellStudio::Validate(Options, Error));
	Options.Zoom = 1.0;

	// The views (#4828): the caster's from behind the launch, the one struck's from behind it, each looking down the
	// flight at Focus; a body at the strike moves the second back by the body's depth.
	AcSpellStudio::EView View = AcSpellStudio::EView::Side;
	TestTrue(TEXT("behind parses"), AcSpellStudio::ParseView(TEXT("Behind"), View) && View == AcSpellStudio::EView::Behind);
	TestFalse(TEXT("an unknown view is refused"), AcSpellStudio::ParseView(TEXT("above"), View));
	AcSpellStudio::EGround Ground = AcSpellStudio::EGround::Pale;
	TestTrue(TEXT("grass parses"), AcSpellStudio::ParseGround(TEXT("grass"), Ground) && Ground == AcSpellStudio::EGround::Grass);
	TestFalse(TEXT("an unknown ground is refused"), AcSpellStudio::ParseGround(TEXT("sand"), Ground));
	const AcSpellStudio::FCamera Side = AcSpellStudio::GetProjectileCamera(Options);
	TestTrue(TEXT("side-on looks across the flight"), Side.Eye.Y > Options.DistanceCm && FMath::IsNearlyZero(Side.Target.X));
	Options.View = AcSpellStudio::EView::Behind;
	Options.Pitch = 15.0;
	const AcSpellStudio::FCamera Behind = AcSpellStudio::GetProjectileCamera(Options);
	const FVector Down = (Behind.Target - Behind.Eye).GetSafeNormal();
	TestTrue(TEXT("behind stands back from the launch, above the flight"),
		Behind.Eye.X < -0.5 * Options.DistanceCm && Behind.Eye.Z > 0.0 && FMath::IsNearlyZero(Behind.Eye.Y, 1.0e-6));
	TestTrue(TEXT("behind looks down the flight"), Down.X > 0.99);
	Options.View = AcSpellStudio::EView::Toward;
	const AcSpellStudio::FCamera Toward = AcSpellStudio::GetProjectileCamera(Options);
	TestTrue(TEXT("toward stands past the strike, looking back"),
		Toward.Eye.X > 0.5 * Options.DistanceCm && (Toward.Target - Toward.Eye).GetSafeNormal().X < -0.99);
	Options.bBody = true;
	TestTrue(TEXT("a body at the strike moves toward back by its depth"),
		FMath::IsNearlyEqual(AcSpellStudio::GetProjectileCamera(Options).Eye.X - Toward.Eye.X, 90.0, 1.0e-6));
	TestTrue(TEXT("a projectile may be seen from any view"), AcSpellStudio::Validate(Options, Error));
	TestNotEqual(TEXT("the view and the body name the sheet"), AcSpellStudio::DefaultStem(Options),
		AcSpellStudio::DefaultStem(AcSpellStudio::FOptions{Options.Look}));
	Options.View = AcSpellStudio::EView::Side;
	Options.bBody = false;
	Options.Pitch = 8.0;

	const FString* AuraLook = Looks.FindByPredicate([](const FString& Look) { return AcSpellStudio::IsAuraLook(Look); });
	if (!AuraLook)
	{
		return true;
	}
	AcSpellStudio::FOptions Aura;
	Aura.Look = *AuraLook;
	Aura.Frames = 4;
	Aura.AuraSeconds = 2.0;
	TestTrue(TEXT("an aura look passes"), AcSpellStudio::Validate(Aura, Error));
	TestEqual(TEXT("an aura's frames run over its seconds"), AcSpellStudio::GetFrameSeconds(Aura, 3), 2.0);
	Aura.Tint = TEXT("#3D8BFF");
	TestTrue(TEXT("a #RRGGBB tint passes"), AcSpellStudio::Validate(Aura, Error));
	Aura.Tint = TEXT("blue");
	TestFalse(TEXT("another tint is refused"), AcSpellStudio::Validate(Aura, Error));
	Aura.Tint.Reset();
	Aura.View = AcSpellStudio::EView::Behind;
	TestFalse(TEXT("an aura is seen from the front only"), AcSpellStudio::Validate(Aura, Error));
	return true;
}
#endif
