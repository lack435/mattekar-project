#include "AcSkyLights.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Misc/AutomationTest.h"

// #10458: the sun's disc flew over the night sky at midnight, because the light that draws it travelled from the
// west to the east. A sky light may take another place only while it is dark.

namespace
{
	constexpr uint32 Pale = 1;
	constexpr uint32 Red = 2;
	constexpr float SkyFrameTime = 1.0f / 60.0f;
	constexpr double MoonMotion = 0.16 / 60.0; // degrees a frame

	FAcGroundLightBody MakeSkyBody(uint32 Id, double Degrees)
	{
		return {Id, FVector(0.0, FMath::Cos(FMath::DegreesToRadians(Degrees)), FMath::Sin(FMath::DegreesToRadians(Degrees)))};
	}

	struct FSkyRun
	{
		FAcSkyLights Lights;
		double LargestLitTurn = 0.0;
		float LargestStep = 0.0f; // of the light from any one place
		float DarkestSum = 1.0f;

		void Step(const TArray<FAcGroundLightBody>& Bodies, const FAcGroundLightBody* Second = nullptr)
		{
			const FAcSkyLights Before = Lights;
			Lights.Follow(Bodies, 1.0f, Second, 0.4f, 1.0f - FMath::Exp(-SkyFrameTime), SkyFrameTime);
			if (!Before.bValid)
			{
				return; // the first placing
			}
			// The two lights look the same, so a place is matched, not a light.
			for (const FAcSkyLight* Now : {&Lights.Primary, &Lights.Second})
			{
				double Turn = 180.0;
				float Was = 0.0f;
				for (const FAcSkyLight* Old : {&Before.Primary, &Before.Second})
				{
					const double Degrees = Old->Body.DegreesFrom(Now->Body);
					if (Old->IsLit() && Degrees < Turn)
					{
						Turn = Degrees;
						Was = Old->Level;
					}
				}
				if (Turn > 3.0)
				{
					Was = 0.0f;
				}
				else if (Now->IsLit())
				{
					LargestLitTurn = FMath::Max(LargestLitTurn, Turn);
				}
				LargestStep = FMath::Max(LargestStep, FMath::Abs(Now->Level - Was));
			}
			DarkestSum = FMath::Min(DarkestSum, Lights.Primary.Level + Lights.Second.Level);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSkyLightsTest,
	"Mattekar.Lighting.SkyLightsNeverTravel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSkyLightsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Check = [this](const TCHAR* What, const FSkyRun& Run, uint32 Expected)
	{
		TestTrue(FString::Printf(TEXT("%s: no lit light travels"), What), Run.LargestLitTurn <= MoonMotion * 1.5);
		TestTrue(FString::Printf(TEXT("%s: no place jumps in strength"), What), Run.LargestStep < 0.03f);
		TestTrue(FString::Printf(TEXT("%s: the sky stays lit"), What), Run.DarkestSum > 0.98f);
		TestEqual(FString::Printf(TEXT("%s: ends at the new body"), What), Run.Lights.Primary.Body.Id, Expected);
		TestEqual(FString::Printf(TEXT("%s: ends at full strength"), What), Run.Lights.Primary.Level, 1.0f);
	};
	const int32 Frames = 1200;

	// Midnight without a moon: the stand-in sun in the west, whose azimuth starts to turn before that
	// is known for a turn and waits, then the same body in the east.
	FSkyRun Midnight;
	Midnight.Step({MakeSkyBody(0, 166.0)});
	for (int32 Index = 0; Index < 480; ++Index)
	{
		Midnight.Step({MakeSkyBody(0, 166.0 - 0.37 * FMath::Min(Index, 2))});
	}
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		Midnight.Step({MakeSkyBody(0, 14.0)});
	}
	Check(TEXT("midnight"), Midnight, 0);
	TestTrue(TEXT("midnight: ends in the east"), Midnight.Lights.Primary.Body.Dir == MakeSkyBody(0, 14.0).Dir);
	TestFalse(TEXT("midnight: the west goes dark"), Midnight.Lights.Second.IsLit());

	// Two moons change rank: the lights change roles and stay with their moons.
	FSkyRun Ranks;
	FAcGroundLightBody PaleNow = MakeSkyBody(Pale, 150.0);
	FAcGroundLightBody RedNow = MakeSkyBody(Red, 60.0);
	Ranks.Step({PaleNow, RedNow}, &RedNow);
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		PaleNow = MakeSkyBody(Pale, 150.0 + Index * MoonMotion);
		RedNow = MakeSkyBody(Red, 60.0 + Index * MoonMotion);
		Ranks.Step({RedNow, PaleNow}, &PaleNow);
	}
	Check(TEXT("rank change"), Ranks, Red);
	TestEqual(TEXT("rank change: the second light is at the other moon"), Ranks.Lights.Second.Body.Id, Pale);
	TestEqual(TEXT("rank change: at its own level"), Ranks.Lights.Second.Level, 0.4f);

	// Dawn with both moons up: both lights are in use, so the second one goes dark before the sun gets it.
	FSkyRun Dawn;
	Dawn.Step({PaleNow, RedNow, MakeSkyBody(0, 8.0)}, &RedNow);
	for (int32 Index = 0; Index < Frames; ++Index)
	{
		Dawn.Step({MakeSkyBody(0, 8.0), PaleNow, RedNow}, &PaleNow);
	}
	Check(TEXT("dawn"), Dawn, 0);
	TestEqual(TEXT("dawn: the brighter moon keeps a light"), Dawn.Lights.Second.Body.Id, Pale);

	// Dusk: the light on the sky stays up while the sun goes down to the 0.9 degrees where the client stops it. The
	// disc follows the sun, takes over at the light's own place and is out before the sun stops.
	FSkyRun Dusk;
	bool bWasApart = false;
	float DiscBefore = 1.0f;
	float LargestDiscStep = 0.0f;
	double HandOver = 0.0;
	for (double SunHeight = 14.0; SunHeight > 0.9; SunHeight -= 0.002)
	{
		const FVector ToSun = MakeSkyBody(0, 180.0 - SunHeight).Dir;
		Dusk.Step({MakeSkyBody(0, 180.0 - FMath::Max(SunHeight, 8.0 + 0.5 * (8.0 - SunHeight)))});
		Dusk.Lights.FollowSunDisc(&ToSun);
		if (Dusk.Lights.bDiscApart)
		{
			HandOver = bWasApart ? HandOver : Dusk.Lights.Primary.Body.DegreesFrom({0, Dusk.Lights.DiscDir});
			TestTrue(TEXT("dusk: the disc is at the sun"), Dusk.Lights.DiscDir.Equals(ToSun, 1e-6));
			LargestDiscStep = FMath::Max(LargestDiscStep, FMath::Abs(Dusk.Lights.Disc - DiscBefore));
			DiscBefore = Dusk.Lights.Disc;
		}
		bWasApart = Dusk.Lights.bDiscApart;
	}
	TestTrue(TEXT("dusk: the disc leaves the light"), bWasApart);
	TestTrue(TEXT("dusk: without a jump"), HandOver < 0.05);
	TestTrue(TEXT("dusk: the disc fades smoothly"), LargestDiscStep < 0.02f);
	TestEqual(TEXT("dusk: the disc is out at the horizon"), Dusk.Lights.Disc, 0.0f);

	// Without moonlight (ac.MoonLux 0) the light stays at the sun, and its own disc goes out the same way.
	FAcSkyLights Plain;
	const auto PlainDisc = [&Plain](double SunHeight)
	{
		const FAcGroundLightBody Sun = MakeSkyBody(0, SunHeight);
		Plain.Follow(MakeArrayView(&Sun, 1), 1.0f, nullptr, 0.0f, 1.0f, SkyFrameTime);
		Plain.FollowSunDisc(&Sun.Dir);
		return Plain.bDiscApart ? -1.0f : Plain.Disc;
	};
	TestEqual(TEXT("no moonlight: the full disc by day"), PlainDisc(40.0), 1.0f);
	TestTrue(TEXT("no moonlight: the disc fades"), PlainDisc(2.0) > 0.0f && PlainDisc(2.0) < 1.0f);
	TestEqual(TEXT("no moonlight: the disc is out at the horizon"), PlainDisc(0.9), 0.0f);

	// A night sky light far from the sun never gets its disc back, and a moon's light is not used for it.
	const FVector MorningSun = MakeSkyBody(0, 30.0).Dir;
	const FVector RisingSun = MakeSkyBody(0, 0.5).Dir;
	const FVector RisenSun = MakeSkyBody(0, 6.0).Dir;
	Midnight.Lights.FollowSunDisc(nullptr);
	Midnight.Lights.FollowSunDisc(&MorningSun);
	TestFalse(TEXT("night: no disc"), Midnight.Lights.bDiscApart);
	Dawn.Lights.FollowSunDisc(&MorningSun);
	TestFalse(TEXT("dawn: the moon keeps its light"), Dawn.Lights.bDiscApart);

	// Dawn after a night without a moon: the disc comes up with the sun, below the light that still stands high.
	Midnight.Lights.FollowSunDisc(&RisingSun);
	TestEqual(TEXT("sunrise: no disc at the horizon yet"), Midnight.Lights.Disc, 0.0f);
	Midnight.Lights.FollowSunDisc(&RisenSun);
	TestTrue(TEXT("sunrise: the disc is at the sun"), Midnight.Lights.Disc == 1.0f && Midnight.Lights.DiscDir.Equals(RisenSun, 1e-6));

	// After a jump of the clock, indoors or a relogin the lights stand at their bodies at once.
	Midnight.Lights.bValid = false;
	Midnight.Step({PaleNow});
	TestEqual(TEXT("a reset takes the wanted body"), Midnight.Lights.Primary.Body.Id, Pale);
	TestEqual(TEXT("a reset is at full strength"), Midnight.Lights.Primary.Level, 1.0f);
	return true;
}

#endif
