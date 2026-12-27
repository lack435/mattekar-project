#include "AcDepthOfField.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace
{
	// Sets a cvar for the test at console priority and puts it back afterwards without leaving a
	// console layer behind unless one was already there.
	struct FDepthOfFieldTestCVar
	{
		IConsoleVariable* Variable = nullptr;
		FString SavedValue;
		bool bSavedByConsole = false;

		FDepthOfFieldTestCVar(const TCHAR* Name, float Value)
		{
			Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			check(Variable);
			SavedValue = Variable->GetString();
			bSavedByConsole = (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
			Variable->Set(Value, ECVF_SetByConsole);
		}

		~FDepthOfFieldTestCVar()
		{
			if (bSavedByConsole)
			{
				Variable->Set(*SavedValue, ECVF_SetByConsole);
			}
			else
			{
				Variable->Unset(ECVF_SetByConsole);
			}
		}
	};

	// Drops a console layer for the test (a value typed there outranks the code layer under test)
	// and puts it back afterwards.
	struct FDepthOfFieldTestConsoleAside
	{
		IConsoleVariable* Variable = nullptr;
		FString SavedValue;
		bool bHadConsoleLayer = false;

		explicit FDepthOfFieldTestConsoleAside(IConsoleVariable* InVariable)
			: Variable(InVariable)
		{
			if (!Variable)
			{
				return;
			}
			bHadConsoleLayer = (Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByConsole;
			if (bHadConsoleLayer)
			{
				SavedValue = Variable->GetString();
				Variable->Unset(ECVF_SetByConsole);
			}
		}

		~FDepthOfFieldTestConsoleAside()
		{
			if (Variable && bHadConsoleLayer)
			{
				Variable->Set(*SavedValue, ECVF_SetByConsole);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDepthOfFieldPolicyTest,
	"Mattekar.Camera.DepthOfField.Policy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDepthOfFieldPolicyTest::RunTest(const FString&)
{
	FDepthOfFieldTestCVar Switch(TEXT("ac.DepthOfField"), 1.0f);
	FDepthOfFieldTestCVar Km(TEXT("ac.DofBlurKm"), -1.0f);
	FDepthOfFieldTestCVar Radius(TEXT("ac.DofBlurRadius"), -1.0f);
	constexpr int32 High = 2;
	constexpr int32 Ultra = 3;
	constexpr int32 LowWindow = 5;
	constexpr int32 UltraWindow = 8;

	FPostProcessSettings Settings;
	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Gameplay, 450.0f, High, LowWindow);
	TestNearlyEqual(TEXT("gameplay focuses on the player"), Settings.DepthOfFieldFocalDistance, 450.0f);
	TestTrue(TEXT("gameplay softens the distance"), Settings.DepthOfFieldDepthBlurRadius > 0.0f);
	const float HighHalfKm = Settings.DepthOfFieldDepthBlurAmount;
	const float GameplayFstop = Settings.DepthOfFieldFstop;
	// #4734: the far terrain starts at the window's edge, (radius + 0.5) landblocks of 192 m ahead; the
	// distance blur is half grown there on High, so what lies past it is the softer part.
	TestNearlyEqual(TEXT("High's blur is half grown at the full-detail edge"), HighHalfKm, 5.5f * 0.192f, 0.001f);
	// 0.2 km read as a miniature (tilt-shift); even the nearest edge stays well past it.
	TestTrue(TEXT("the blur never builds through the middle distance"), HighHalfKm > 0.75f);

	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Gameplay, 450.0f, High, UltraWindow);
	TestTrue(TEXT("a longer window holds the sharpness farther"), Settings.DepthOfFieldDepthBlurAmount > HighHalfKm);

	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Gameplay, 450.0f, Ultra, LowWindow);
	TestTrue(TEXT("Ultra pushes the distance blur farther out than High"),
		Settings.DepthOfFieldDepthBlurAmount > HighHalfKm);
	TestNearlyEqual(TEXT("the blur stays subtle at 0.5 px (#8816)"), Settings.DepthOfFieldDepthBlurRadius, 0.5f);

	Km.Variable->Set(0.5f, ECVF_SetByConsole);
	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Gameplay, 450.0f, Ultra, UltraWindow);
	TestNearlyEqual(TEXT("ac.DofBlurKm overrides the window and tier"), Settings.DepthOfFieldDepthBlurAmount, 0.5f);

	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Cinematic, 900.0f, High, LowWindow);
	TestTrue(TEXT("a cinematic path opens the lens wider than gameplay"), Settings.DepthOfFieldFstop < GameplayFstop);

	// Off must clear what an earlier frame set: the camera's settings persist across frames.
	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Off, 900.0f, High, LowWindow);
	TestTrue(TEXT("off overrides the focal distance"), Settings.bOverride_DepthOfFieldFocalDistance);
	TestEqual(TEXT("off has no focal distance"), Settings.DepthOfFieldFocalDistance, 0.0f);
	TestEqual(TEXT("off has no depth blur"), Settings.DepthOfFieldDepthBlurRadius, 0.0f);

	Switch.Variable->Set(0, ECVF_SetByConsole);
	AcDepthOfField::Apply(Settings, EAcDepthOfFieldShot::Cinematic, 900.0f, High, LowWindow);
	TestEqual(TEXT("the developer switch turns every shot off"), Settings.DepthOfFieldDepthBlurRadius, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcDepthOfFieldSkyTest,
	"Mattekar.Camera.DepthOfField.SkyStaysSharp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcDepthOfFieldSkyTest::RunTest(const FString&)
{
	FDepthOfFieldTestCVar Switch(TEXT("ac.DepthOfField"), 1.0f);
	IConsoleVariable* AutoBeforeDof = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Translucency.AutoBeforeDOF"));
	if (!TestNotNull(TEXT("the engine rebinning cvar exists"), AutoBeforeDof))
	{
		return false;
	}
	IConsoleVariable* SkyCutoff = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DOF.SkyCutoffDistance"));
	if (!TestNotNull(TEXT("the engine sky DOF cutoff cvar exists"), SkyCutoff))
	{
		return false;
	}
	FDepthOfFieldTestConsoleAside ConsoleAside(AutoBeforeDof);
	FDepthOfFieldTestConsoleAside SkyCutoffAside(SkyCutoff);
	// Two stand-in owners, as two PIE worlds' cameras would be; only their addresses matter.
	const UObject& WorldA = *GetTransientPackage();
	const UObject& WorldB = *UObject::StaticClass();
	AcDepthOfField::ApplySkyTranslucency(WorldA, EAcDepthOfFieldShot::Off);
	AcDepthOfField::ApplySkyTranslucency(WorldB, EAcDepthOfFieldShot::Off);
	const float Before = AutoBeforeDof->GetFloat();
	const int32 BeforeSetBy = AutoBeforeDof->GetFlags() & ECVF_SetByMask;
	const float BeforeCutoff = SkyCutoff->GetFloat();
	const int32 BeforeCutoffSetBy = SkyCutoff->GetFlags() & ECVF_SetByMask;

	AcDepthOfField::ApplySkyTranslucency(WorldA, EAcDepthOfFieldShot::Gameplay);
	TestTrue(TEXT("gameplay keeps After DOF translucency after DOF"), AutoBeforeDof->GetFloat() < 0.0f);
	TestTrue(TEXT("gameplay holds the sky DOF cutoff so volumetric clouds stay sharp"), SkyCutoff->GetFloat() >= 1500000.0f);
	AcDepthOfField::ApplySkyTranslucency(WorldA, EAcDepthOfFieldShot::Cinematic);
	TestEqual(TEXT("a cinematic lens gets the rebinning back"), AutoBeforeDof->GetFloat(), Before);
	TestEqual(TEXT("the release restores the priority, not just the value"),
		AutoBeforeDof->GetFlags() & ECVF_SetByMask, BeforeSetBy);
	TestEqual(TEXT("a cinematic lens gets sky DOF back"), SkyCutoff->GetFloat(), BeforeCutoff);
	TestEqual(TEXT("the release restores sky cutoff priority"),
		SkyCutoff->GetFlags() & ECVF_SetByMask, BeforeCutoffSetBy);

	AcDepthOfField::ApplySkyTranslucency(WorldA, EAcDepthOfFieldShot::Gameplay);
	AcDepthOfField::ApplySkyTranslucency(WorldB, EAcDepthOfFieldShot::Gameplay);
	AcDepthOfField::ApplySkyTranslucency(WorldA, EAcDepthOfFieldShot::Off);
	TestTrue(TEXT("one world letting go leaves another world's hold"), AutoBeforeDof->GetFloat() < 0.0f);
	TestTrue(TEXT("one world letting go leaves the sky cutoff held"), SkyCutoff->GetFloat() >= 1500000.0f);
	AcDepthOfField::ApplySkyTranslucency(WorldB, EAcDepthOfFieldShot::Off);
	TestEqual(TEXT("the last world letting go gives the cvar back"), AutoBeforeDof->GetFloat(), Before);
	TestEqual(TEXT("the last world letting go releases the sky cutoff"), SkyCutoff->GetFloat(), BeforeCutoff);
	return true;
}

#endif
