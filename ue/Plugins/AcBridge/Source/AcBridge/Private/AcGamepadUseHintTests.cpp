#include "AcGamepadUseHint.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// #10023: what a gamepad's use button would use, kept calm on screen.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadUseHintTest, "Mattekar.Input.Gamepad.UseHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadUseHintTest::RunTest(const FString&)
{
	constexpr float Frame = 0.02f;
	FAcGamepadUseHint Hint;
	uint32 Answer = 1;
	const auto Run = [&Hint, &Answer](float Seconds, bool bWanted = true)
	{
		int32 Asked = 0;
		for (float Time = 0.0f; Time < Seconds; Time += Frame)
		{
			if (Hint.Tick(bWanted, Frame))
			{
				++Asked;
				FAcNativeUseHint Given;
				Given.ObjectId = Answer;
				Hint.Answer(Given);
			}
		}
		return Asked;
	};
	const int32 Asked = Run(1.0f);
	TestTrue(TEXT("a few questions a second"), Asked >= 5 && Asked <= 8);
	TestEqual(TEXT("shown"), Hint.GetShown().ObjectId, 1u);
	TestEqual(TEXT("in full"), Hint.GetMarkOpacity(), 1.0f);
	Answer = 2;
	Hint.NotePressed();
	Run(Frame);
	TestEqual(TEXT("after a press the next one shows at once"), Hint.GetShown().ObjectId, 2u);
	TestTrue(TEXT("its marker fades in, the line stays"), Hint.GetMarkOpacity() < 0.5f && Hint.GetLineOpacity() == 1.0f);
	Run(0.5f);
	Answer = 0;
	Hint.NotePressed();
	Run(0.1f);
	TestEqual(TEXT("nothing for a moment is waited out"), Hint.GetLineOpacity(), 1.0f);
	Run(0.6f);
	TestTrue(TEXT("then it is gone"), Hint.GetLineOpacity() == 0.0f && Hint.GetShown().ObjectId == 0);
	Answer = 3;
	Run(0.5f);
	TestEqual(TEXT("nobody asks while a window has the pad"), Run(0.3f, false), 0);
	TestTrue(TEXT("and it is gone at once"), Hint.GetLineOpacity() == 0.0f && Hint.GetShown().ObjectId == 0);

	int32 Looks = 0;
	double Now = 10.0;
	const auto Look = [&Hint, &Looks, &Now](const FVector& At)
	{
		Looks = 0;
		return Hint.FindBehindWalls({11, 12, 13, 14, 15, 16, 17, 18}, At, Now, [&Looks](uint32 Id)
		{
			++Looks;
			return Id == 12;
		});
	};
	TestTrue(TEXT("the nearest are looked at, the rest count as hidden"),
		Look(FVector::ZeroVector) == TArray<uint32>({12, 17, 18}) && Looks == 6);
	TestTrue(TEXT("the rest the next time"), Look(FVector::ZeroVector) == TArray<uint32>{12} && Looks == 2);
	TestTrue(TEXT("standing still nobody is looked at again"), Look(FVector::ZeroVector) == TArray<uint32>{12} && Looks == 0);
	TestTrue(TEXT("a step on, they are"), Look(FVector(100.0, 0.0, 0.0)) == TArray<uint32>{12} && Looks == 6);
	Now += 5.0;
	Look(FVector(100.0, 0.0, 0.0));
	TestEqual(TEXT("and after a while"), Looks, 6);
	return true;
}

#endif
