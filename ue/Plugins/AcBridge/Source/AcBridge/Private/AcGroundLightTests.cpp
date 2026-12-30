#include "AcGroundLight.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// #10291: at midnight, at moonrise and at dawn the shadow-casting light travelled over the sky to its new place
// and swept every shadow over the ground. It may turn from one place to another only while it gives no light.

namespace
{
	constexpr uint32 Pale = 1;
	constexpr uint32 Red = 2;
	constexpr float GroundFrameTime = 1.0f / 60.0f;
	constexpr float GroundFadeTime = 3.0f;
	/** The fastest a moon moves on its own arc, in degrees a frame (0.16 a second). */
	constexpr double OwnMotion = 0.16 / 60.0;

	/** A body on an east-west arc, Degrees up from the east. */
	FAcGroundLightBody MakeBody(uint32 Id, double Degrees)
	{
		return {Id, FVector(0.0, FMath::Cos(FMath::DegreesToRadians(Degrees)), FMath::Sin(FMath::DegreesToRadians(Degrees))),
			FLinearColor::White};
	}

	struct FRun
	{
		FAcGroundLight Light;
		double LargestLitTurn = 0.0;
		double LitTravel = 0.0;
		float LargestStep = 0.0f;
		float Darkest = 1.0f;

		/** FollowedTurn: how far the light may follow a turn before it knows it for one, in degrees. */
		void Step(const TArray<FAcGroundLightBody>& Bodies, double FollowedTurn = 0.0)
		{
			const FAcGroundLight Before = Light;
			Light.Follow(Bodies, GroundFrameTime, GroundFadeTime);
			const double Turn = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(
				FVector::DotProduct(Before.Body.Dir, Light.Body.Dir), -1.0, 1.0)));
			// A frame shows the new direction with the new strength.
			if (Light.GetStrength() > 0.0f)
			{
				LitTravel += Turn;
				if (LitTravel > FollowedTurn)
				{
					LargestLitTurn = FMath::Max(LargestLitTurn, Turn);
				}
			}
			LargestStep = FMath::Max(LargestStep, FMath::Abs(Light.GetStrength() - Before.GetStrength()));
			Darkest = FMath::Min(Darkest, Light.GetStrength());
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGroundLightTest,
	"Mattekar.Lighting.GroundLightTurnsInTheDark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGroundLightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Check = [this](const TCHAR* What, const FRun& Run, uint32 Expected)
	{
		TestTrue(FString::Printf(TEXT("%s: never turns while lit"), What), Run.LargestLitTurn <= OwnMotion * 1.5);
		TestTrue(FString::Printf(TEXT("%s: no jump in strength"), What), Run.LargestStep < 0.02f);
		TestEqual(FString::Printf(TEXT("%s: goes dark"), What), Run.Darkest, 0.0f);
		TestEqual(FString::Printf(TEXT("%s: follows the new body"), What), Run.Light.Body.Id, Expected);
		TestEqual(FString::Printf(TEXT("%s: ends at full light"), What), Run.Light.GetStrength(), 1.0f);
	};
	const auto Start = [](const FAcGroundLightBody& Body)
	{
		FRun Run;
		Run.Light.Follow(MakeArrayView(&Body, 1), 0.0f, GroundFadeTime);
		return Run;
	};
	const int32 Frames = FMath::CeilToInt32(2.5f * GroundFadeTime / GroundFrameTime);

	// Both moons are up and the other one becomes the brighter; both keep moving.
	FRun Swap = Start(MakeBody(Pale, 150.0));
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		Swap.Step({MakeBody(Red, 60.0 + Index * OwnMotion), MakeBody(Pale, 150.0 + Index * OwnMotion)});
	}
	Check(TEXT("moon swap"), Swap, Red);
	TestTrue(TEXT("the settled light is exactly at its moon"),
		Swap.Light.Body.Dir == MakeBody(Red, 60.0 + (Frames - 1) * OwnMotion).Dir);

	// The last moon sets: it is gone from the sky while its light still fades out.
	FRun Moonset = Start(MakeBody(Pale, 168.0));
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		Moonset.Step({MakeBody(0, 14.0)});
	}
	Check(TEXT("last moon sets"), Moonset, 0);

	// The first moon rises over the night's stand-in light.
	FRun Moonrise = Start(MakeBody(0, 166.0));
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		Moonrise.Step({MakeBody(Red, 12.0 + Index * OwnMotion), MakeBody(0, 166.0)});
	}
	Check(TEXT("first moon rises"), Moonrise, Red);

	// Midnight without a moon: the client's data turns the stand-in light from west to east in 7.6 seconds. The
	// light waits that out where it stands, then fades over once.
	FRun Midnight = Start(MakeBody(0, 166.0));
	const int32 TurnFrames = FMath::CeilToInt32(7.6f / GroundFrameTime);
	for (int32 Index = 0; Index < TurnFrames + Frames; ++Index)
	{
		Midnight.Step({MakeBody(0, FMath::Lerp(166.0, 14.0, FMath::Min(1.0, Index / static_cast<double>(TurnFrames))))},
			0.55);
		if (Index == TurnFrames)
		{
			TestEqual(TEXT("midnight: full light while the data turns"), Midnight.Darkest, 1.0f);
		}
	}
	Check(TEXT("midnight"), Midnight, 0);
	TestTrue(TEXT("midnight ends in the east"), Midnight.Light.Body.Dir.Equals(MakeBody(0, 14.0).Dir, 1e-6));

	// A long frame moves a body further than a tick does; that is still its own motion.
	FRun Hitch = Start(MakeBody(Pale, 100.0));
	Hitch.Light.Follow(TArray<FAcGroundLightBody>{MakeBody(Pale, 100.8)}, 5.0f, GroundFadeTime);
	TestTrue(TEXT("a long frame is followed"), Hitch.Light.Body.Dir == MakeBody(Pale, 100.8).Dir);
	TestEqual(TEXT("a long frame keeps full light"), Hitch.Light.GetStrength(), 1.0f);

	// The old moon becomes the brighter again halfway: its light comes back without a turn.
	FRun Back = Start(MakeBody(Pale, 100.0));
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		const bool bOther = Index * GroundFrameTime < GroundFadeTime * 0.5f;
		Back.Step(bOther ? TArray<FAcGroundLightBody>{MakeBody(Red, 60.0), MakeBody(Pale, 100.0)}
			: TArray<FAcGroundLightBody>{MakeBody(Pale, 100.0), MakeBody(Red, 60.0)});
	}
	TestEqual(TEXT("a change taken back never turns the light"), Back.LargestLitTurn, 0.0, 0.0001);
	TestTrue(TEXT("a change taken back never goes dark"), Back.Darkest > 0.3f);
	TestEqual(TEXT("a change taken back ends at full light"), Back.Light.GetStrength(), 1.0f);

	// After indoors or a relogin the light stands at its body at once.
	Back.Light.bValid = false;
	Back.Step({MakeBody(Red, 60.0)});
	TestEqual(TEXT("a reset takes the wanted body"), Back.Light.Body.Id, Red);
	TestEqual(TEXT("a reset is at full light"), Back.Light.GetStrength(), 1.0f);
	return true;
}

#endif
