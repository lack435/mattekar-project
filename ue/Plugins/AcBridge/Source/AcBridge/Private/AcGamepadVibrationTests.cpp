#include "AcGamepadVibrationDomain.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadTestSwitch.h"
#include "AcUiModel.h"

#include "Misc/AutomationTest.h"

// #9506: what makes the pad vibrate and what stops it. The strength's row is AcSettingsBindingCaptureTests.cpp.

namespace AcGamepadVibrationTests
{
	/** A player at full health with the pad in hand. */
	struct FScene
	{
		FScene()
		{
			Now.bPlays = true;
			Now.Health = Now.HealthMax = 100;
			Now.Level = 10;
			Run(2.0f);
		}

		/** The strongest either motor gets over Seconds. */
		float Run(float Seconds)
		{
			float Strongest = 0.0f;
			for (float Time = 0.0f; Time < Seconds; Time += 0.016f)
			{
				const FAcGamepadVibration::FMotors Motors = Vibration.Update(Now, 0.016f);
				Strongest = FMath::Max3(Strongest, Motors.Large, Motors.Small);
			}
			return Strongest;
		}

		FAcGamepadVibration Vibration;
		FAcGamepadVibration::FInputs Now;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadVibrationEventsTest, "Mattekar.Input.Gamepad.Vibration.WhatShakes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadVibrationEventsTest::RunTest(const FString&)
{
	const FScopedGamepadSwitch Switch(true);
	AcGamepadVibrationTests::FScene Scene;
	FAcGamepadVibration& Vibration = Scene.Vibration;
	TestEqual(TEXT("entering the world is quiet"), Scene.Run(1.0f), 0.0f);

	Vibration.TakeHit(0.01f);
	TestEqual(TEXT("a scratch is nothing"), Scene.Run(1.0f), 0.0f);
	Vibration.TakeHit(0.05f);
	const float Light = Scene.Run(1.0f);
	Vibration.TakeHit(0.3f);
	const float Hard = Scene.Run(1.0f);
	TestTrue(TEXT("a hit shakes by its share of health"), Light > 0.0f && Hard > Light * 2.0f);
	TestEqual(TEXT("and is over within a second"), Scene.Run(0.1f), 0.0f);
	Vibration.TakeHit(0.3f);
	Vibration.TakeHit(0.05f);
	TestEqual(TEXT("a light hit does not cut a hard one short"), Scene.Run(1.0f), Hard, 0.01f);

	Vibration.LandHit(0.1f, false);
	TestEqual(TEXT("a plain hit on a target is nothing"), Scene.Run(1.0f), 0.0f);
	Vibration.LandHit(0.1f, true);
	TestTrue(TEXT("a critical one is felt"), Scene.Run(1.0f) > 0.0f);
	Vibration.LandHit(0.5f, false);
	TestTrue(TEXT("and a heavy one"), Scene.Run(1.0f) > 0.0f);

	Scene.Now.Health = 90;
	TestEqual(TEXT("health lost to neither a hit nor a fall is nothing"), Scene.Run(1.0f), 0.0f);
	Scene.Now.bFalling = true;
	TestEqual(TEXT("nor is falling"), Scene.Run(1.0f), 0.0f);
	Scene.Now.bFalling = false;
	TestEqual(TEXT("nor landing on both feet"), Scene.Run(0.2f), 0.0f);
	Scene.Now.Health = 70;
	TestTrue(TEXT("a landing that hurts is felt"), Scene.Run(0.5f) > 0.0f);

	Scene.Now.bFalling = true;
	Scene.Run(0.1f);
	Scene.Now.bFalling = false;
	Scene.Now.Health = Scene.Now.HealthMax = 50;
	TestEqual(TEXT("a maximum that drops takes health and is not felt"), Scene.Run(1.0f), 0.0f);
	Scene.Now.HealthMax = 100;
	Scene.Run(0.1f);

	FAcUiVitalChange Drain;
	Drain.Amount = 20;
	Vibration.TakeVitalChange(Drain, 100);
	TestEqual(TEXT("health spent on the player's own spell is nothing"), Scene.Run(1.0f), 0.0f);
	Drain.Name = TEXT("Drudge Skulker");
	Vibration.TakeVitalChange(Drain, 100);
	TestTrue(TEXT("health another's spell takes is felt"), Scene.Run(1.0f) > 0.0f);
	Drain.bPeriodic = true;
	Vibration.TakeVitalChange(Drain, 100);
	TestEqual(TEXT("a poison's tick is not"), Scene.Run(1.0f), 0.0f);

	Scene.Now.Level = 11;
	TestTrue(TEXT("a level is felt"), Scene.Run(1.0f) > 0.0f);
	Scene.Now.Health = 0;
	TestTrue(TEXT("and death"), Scene.Run(1.0f) > 0.0f);
	Scene.Now.Health = 100;
	TestEqual(TEXT("coming back is quiet"), Scene.Run(1.0f), 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadVibrationStopsTest, "Mattekar.Input.Gamepad.Vibration.WhatStopsIt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadVibrationStopsTest::RunTest(const FString&)
{
	FScopedGamepadSwitch Switch(true);
	AcGamepadVibrationTests::FScene Scene;
	const auto Hit = [&Scene]()
	{
		Scene.Vibration.TakeHit(0.3f);
		return Scene.Run(0.03f);
	};
	const float Full = Hit();
	TestTrue(TEXT("a hit shakes"), Full > 0.0f);
	Scene.Now.bPlays = false;
	TestEqual(TEXT("a menu stops it at once"), Scene.Run(0.016f), 0.0f);
	Hit();
	Scene.Now.Health = 0;
	Scene.Now.Level = 11;
	Scene.Run(0.016f);
	Scene.Now.bPlays = true;
	TestEqual(TEXT("and nothing waited for it to close"), Scene.Run(1.0f), 0.0f);

	Hit();
	Scene.Vibration.Stop();
	TestEqual(TEXT("a pad pulled out stops it"), Scene.Run(1.0f), 0.0f);

	Scene.Now.Strength = 0.5f;
	TestEqual(TEXT("half the strength is half as hard"), Hit(), Full * 0.5f, 0.01f);
	Scene.Now.Strength = 0.0f;
	TestEqual(TEXT("and none is off"), Hit(), 0.0f);
	const float Sample = FAcGamepadVibration::GetSample(1.0f).Large;
	TestTrue(TEXT("setting the strength is felt"), Sample > 0.0f);
	TestEqual(TEXT("by how hard it is"), FAcGamepadVibration::GetSample(0.5f).Large, Sample * 0.5f, 0.001f);
	TestEqual(TEXT("and not when off"), FAcGamepadVibration::GetSample(0.0f).Large, 0.0f);
	Scene.Now.Strength = 1.0f;
	Switch.Set(false);
	TestEqual(TEXT("with the gamepad switched off there is no sample"), FAcGamepadVibration::GetSample(1.0f).Large, 0.0f);
	TestEqual(TEXT("with the gamepad switched off nothing shakes"), Hit(), 0.0f);
	return true;
}

#endif
