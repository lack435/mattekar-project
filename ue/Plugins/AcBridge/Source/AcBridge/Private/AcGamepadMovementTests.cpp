#include "AcGamepadMovement.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"

#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #9506: the movement stick as the keys a keyboard player has.

namespace AcGamepadMovementTests
{
	static constexpr float Frame = 1.0f / 60.0f;

	/** Plays a stick and notes every change of what is sent; the character turns as it is told to. */
	struct FStickPlayer
	{
		/** Where the pad's stick is, before its dead zone, for Seconds. */
		void Hold(const FVector2D& OnPad, float Seconds)
		{
			for (int32 Step = 0; Step < FMath::Max(FMath::RoundToInt32(Seconds / Frame), 1); ++Step)
			{
				Place(OnPad);
			}
		}
		/** In a straight line from From to To over Seconds. */
		void Travel(const FVector2D& From, const FVector2D& To, float Seconds)
		{
			const int32 Steps = FMath::Max(FMath::RoundToInt32(Seconds / Frame), 1);
			for (int32 Step = 1; Step <= Steps; ++Step)
			{
				Place(FMath::Lerp(From, To, static_cast<double>(Step) / Steps));
			}
		}
		void Place(const FVector2D& OnPad, float Seconds = Frame)
		{
			Last = Movement.Update(AcGamepad::ApplyDeadZone(OnPad, FAcGamepadSettings::DefaultStickDeadZone), Facts, Seconds);
			const uint32 Buttons = Last ? Last->Buttons : 0u;
			Facts.CharacterHeadingDeg = Last ? Last->HeadingDeg : Facts.CharacterHeadingDeg;
			// The gait of a character that goes nowhere is nobody's business.
			const uint32 Now = (Buttons & ~AC_IN_RUN) ? Buttons : 0u;
			if (Now != Sent.Last())
			{
				Sent.Add(Now);
			}
		}
		/** What was sent since the last call, in order. */
		TArray<uint32> Take()
		{
			TArray<uint32> Taken(Sent.GetData() + 1, Sent.Num() - 1);
			const uint32 Now = Sent.Last();
			Sent = {Now};
			return Taken;
		}

		FAcGamepadMovement Movement;
		FAcGamepadMovement::FFacts Facts;
		TOptional<FAcGamepadMovement::FCommand> Last;
		TArray<uint32> Sent{0u};
	};

	static FVector2D Way(double DegreesFromUp, double Push = 1.0)
	{
		const double Radians = FMath::DegreesToRadians(DegreesFromUp);
		return FVector2D(FMath::Sin(Radians), FMath::Cos(Radians)) * Push;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadMovementRunTest, "Mattekar.Input.Gamepad.Movement.OnlyRuns",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadMovementRunTest::RunTest(const FString&)
{
	using namespace AcGamepadMovementTests;
	constexpr uint32 Run = AC_IN_FORWARD | AC_IN_RUN;
	const FVector2D Middle = FVector2D::ZeroVector;
	FStickPlayer Player;
	Player.Facts.FacingDeg = 0.0f;

	Player.Hold(Middle, 0.5f);
	TestEqual(TEXT("a resting stick sends nothing"), Player.Take().Num(), 0);
	for (const float Seconds : {0.0f, 0.05f, 0.3f, 1.5f})
	{
		Player.Travel(Middle, Way(0.0), Seconds);
		Player.Hold(Way(0.0), 0.5f);
		TestEqual(FString::Printf(TEXT("pushed up in %.2f s, it runs, and never walks first"), Seconds), Player.Take(), TArray<uint32>{Run});
		Player.Travel(Way(0.0), Middle, Seconds);
		TestEqual(FString::Printf(TEXT("let go in %.2f s, it stops, once"), Seconds), Player.Take(), TArray<uint32>{0u});
	}
	Player.Hold(Way(0.0), 0.3f);
	Player.Travel(Way(0.0), Way(180.0), 0.1f);
	Player.Hold(Way(180.0), 0.3f);
	const TArray<uint32> Flip = Player.Take();
	TestTrue(TEXT("flipped through its middle, it goes from a run to a backstep and never walks"),
		Flip[0] == Run && Flip.Last() == (AC_IN_BACKWARD | AC_IN_RUN) &&
		!Flip.ContainsByPredicate([](uint32 Buttons) { return Buttons && !(Buttons & AC_IN_RUN); }));
	// A stick let go overshoots its middle.
	Player.Travel(Way(180.0), Way(0.0, 0.3), 0.05f);
	Player.Travel(Way(0.0, 0.3), Middle, 0.03f);
	TestEqual(TEXT("springing back past its middle, it only stops"), Player.Take(), TArray<uint32>{0u});

	FRandomStream Noise(9506);
	const auto Shake = [&Noise](double Size) { return FVector2D(Noise.FRandRange(-Size, Size), Noise.FRandRange(-Size, Size)); };
	for (int32 Step = 0; Step < 600; ++Step)
	{
		Player.Place(Way(0.0, FAcGamepadSettings::DefaultStickDeadZone + 0.01) + Shake(0.03));
	}
	TestEqual(TEXT("held at the edge of its dead zone, it does not start and stop"), Player.Take().Num(), 0);
	Player.Hold(Way(8.0), 0.1f);
	Player.Take();
	for (int32 Step = 0; Step < 600; ++Step)
	{
		Player.Place(Way(8.0, 0.9) + Shake(0.12));
	}
	TestEqual(TEXT("a crooked, shaking push up only runs"), Player.Take().Num(), 0);
	Player.Hold(Middle, 0.1f);
	Player.Take();

	Player.Facts.Gait = EAcGamepadGait::Walk;
	Player.Hold(Way(0.0), 0.5f);
	TestEqual(TEXT("with the walk key held it walks"), Player.Take(), TArray<uint32>{uint32(AC_IN_FORWARD)});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadMovementWalkTest, "Mattekar.Input.Gamepad.Movement.LightPushWalks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadMovementWalkTest::RunTest(const FString&)
{
	using namespace AcGamepadMovementTests;
	constexpr uint32 Walk = AC_IN_FORWARD;
	constexpr uint32 Run = AC_IN_FORWARD | AC_IN_RUN;
	const FVector2D Middle = FVector2D::ZeroVector;
	FStickPlayer Player;
	Player.Facts.FacingDeg = 0.0f;
	Player.Facts.Gait = EAcGamepadGait::ByPush;
	for (const float Seconds : {0.0f, 0.05f, 0.15f, 0.2f})
	{
		Player.Travel(Middle, Way(0.0), Seconds);
		Player.Hold(Way(0.0), 0.3f);
		TestEqual(FString::Printf(TEXT("pushed to the edge in %.2f s, it does not walk first"), Seconds), Player.Take(), TArray<uint32>{Run});
		Player.Travel(Way(0.0), Middle, 0.05f);
		TestEqual(TEXT("nor on its way back"), Player.Take(), TArray<uint32>{0u});
	}
	Player.Travel(Middle, Way(0.0, 0.5), 0.1f);
	Player.Hold(Way(0.0, 0.5), 0.5f);
	TestEqual(TEXT("a light push walks"), Player.Take(), TArray<uint32>{Walk});
	Player.Hold(Way(0.0), 0.2f);
	TestEqual(TEXT("a full one runs"), Player.Take(), TArray<uint32>{Run});
	FRandomStream Noise(9506);
	for (int32 Step = 0; Step < 600; ++Step)
	{
		Player.Place(Way(0.0, 0.67 + Noise.FRandRange(-0.03, 0.03)));
	}
	TestEqual(TEXT("and a push between the two keeps what it does"), Player.Take().Num(), 0);
	Player.Hold(Middle, 0.1f);
	Player.Take();
	Player.Place(Way(0.0, 0.5), 0.5f);
	Player.Hold(Way(0.0), 0.2f);
	TestEqual(TEXT("a push that a long frame caught on its way does not walk first either"), Player.Take(), TArray<uint32>{Run});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadMovementDirectionTest, "Mattekar.Input.Gamepad.Movement.Directions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadMovementDirectionTest::RunTest(const FString&)
{
	using namespace AcGamepadMovementTests;
	constexpr uint32 Up = AC_IN_FORWARD;
	constexpr uint32 Down = AC_IN_BACKWARD;
	constexpr uint32 Right = AC_IN_STRAFE_RIGHT;
	constexpr uint32 Left = AC_IN_STRAFE_LEFT;
	FStickPlayer Player;
	Player.Facts.FacingDeg = 90.0f;
	Player.Facts.CharacterHeadingDeg = 90.0f;
	const TPair<double, uint32> Table[] = {{0.0, Up}, {15.0, Up}, {-20.0, Up}, {45.0, Up | Right}, {-45.0, Up | Left},
		{75.0, Right}, {90.0, Right}, {-90.0, Left}, {110.0, Right}, {135.0, Down | Right}, {-135.0, Down | Left},
		{165.0, Down}, {180.0, Down}};
	for (const TPair<double, uint32>& Row : Table)
	{
		Player.Hold(FVector2D::ZeroVector, Frame);
		Player.Take();
		Player.Hold(Way(Row.Key), 0.3f);
		TestEqual(FString::Printf(TEXT("%.0f degrees from up"), Row.Key), Player.Take(), TArray<uint32>{Row.Value | AC_IN_RUN});
		TestEqual(TEXT("and the character faces as before"), Player.Last.Get({}).HeadingDeg, 90.0f, 0.1f);
	}
	// A thumb already pushing somewhere else reaches every diagonal, well before and well past the middle of it (#10021).
	const TPair<double, uint32> Diagonals[] = {{45.0, Up | Right}, {-45.0, Up | Left}, {135.0, Down | Right}, {-135.0, Down | Left}};
	for (const TPair<double, uint32>& Diagonal : Diagonals)
	{
		for (const double From : {0.0, 90.0, 180.0, -90.0})
		{
			for (const double Off : {-14.0, 0.0, 14.0})
			{
				Player.Hold(FVector2D::ZeroVector, Frame);
				Player.Hold(Way(From), 0.3f);
				Player.Take();
				Player.Hold(Way(Diagonal.Key + Off), 0.1f);
				TestEqual(FString::Printf(TEXT("from %.0f to %.0f degrees"), From, Diagonal.Key + Off),
					Player.Take(), TArray<uint32>{Diagonal.Value | AC_IN_RUN});
			}
		}
	}
	Player.Hold(FVector2D::ZeroVector, Frame);
	Player.Hold(Way(0.0), 0.3f);
	Player.Take();
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Player.Place(Way(Step % 2 ? -27.0 : 27.0));
	}
	TestEqual(TEXT("a run is easy to hold straight"), Player.Take().Num(), 0);
	Player.Hold(FVector2D::ZeroVector, Frame);
	Player.Hold(Way(75.0), 0.1f);
	Player.Take();
	for (int32 Step = 0; Step < 60; ++Step)
	{
		Player.Place(Way(Step % 2 ? 63.0 : 72.0));
	}
	TestEqual(TEXT("a sidestep drifting over the edge does not flicker"), Player.Take().Num(), 0);
	Player.Hold(Way(55.0), 0.1f);
	Player.Hold(Way(72.0), 0.1f);
	TestEqual(TEXT("a clear turn does go forward, and takes as clear a one back"), Player.Take(), TArray<uint32>{Up | Right | AC_IN_RUN});
	Player.Hold(Way(78.0), 0.1f);
	TestEqual(TEXT("to sidestep again"), Player.Take(), TArray<uint32>{Right | AC_IN_RUN});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadMovementFacingTest, "Mattekar.Input.Gamepad.Movement.FacesTheCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadMovementFacingTest::RunTest(const FString&)
{
	using namespace AcGamepadMovementTests;
	constexpr uint32 Run = AC_IN_FORWARD | AC_IN_RUN;
	const FVector2D Middle = FVector2D::ZeroVector;
	FStickPlayer Player;
	Player.Facts.FacingDeg = 180.0f;
	Player.Hold(Middle, 0.5f);
	TestFalse(TEXT("with the stick at rest a turned camera turns nobody"), Player.Last.IsSet());

	Player.Place(Way(0.0));
	TestTrue(TEXT("with the camera in front, a push turns the character before it moves"),
		Player.Last && !(Player.Last->Buttons & ~AC_IN_RUN) &&
		FMath::Abs(FMath::FindDeltaAngleDegrees(0.0f, Player.Last->HeadingDeg)) < 15.0f);
	Player.Hold(Way(0.0), 0.3f);
	TestEqual(TEXT("and then it runs, away from the camera"), Player.Take(), TArray<uint32>{Run});
	TestEqual(TEXT("facing as the camera looks"), Player.Last.Get({}).HeadingDeg, 180.0f, 0.1f);

	for (int32 Step = 0; Step < 120; ++Step)
	{
		Player.Facts.FacingDeg = 180.0f + Step * 3.0f;
		Player.Place(Way(0.0));
	}
	TestEqual(TEXT("a camera turned while running, all the way round, breaks nothing off"), Player.Take().Num(), 0);
	TestEqual(TEXT("and the character went with it"),
		FMath::FindDeltaAngleDegrees(Player.Last.Get({}).HeadingDeg, 180.0f + 119.0f * 3.0f), 0.0f, 0.1f);
	Player.Hold(Middle, Frame);
	Player.Take();

	Player.Facts.FacingDeg = Player.Facts.CharacterHeadingDeg;
	Player.Place(Way(0.0));
	TestEqual(TEXT("with the camera behind, it is off at once"), Player.Take(), TArray<uint32>{Run});
	Player.Facts.FacingDeg.Reset();
	Player.Hold(Way(0.0), 0.1f);
	TestEqual(TEXT("with nothing to face it goes on as it was"), Player.Take().Num(), 0);
	Player.Hold(Middle, Frame);

	Player.Facts.bAutorun = true;
	Player.Facts.CharacterHeadingDeg = 0.0f;
	Player.Facts.FacingDeg = 90.0f;
	Player.Hold(Middle, 0.5f);
	TestTrue(TEXT("autorun is steered by the camera with the stick at rest, and presses nothing"),
		Player.Last && FMath::IsNearlyEqual(Player.Last->HeadingDeg, 90.0f, 0.1f) && Player.Last->Buttons == AC_IN_RUN);
	return true;
}

#endif
