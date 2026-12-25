#include "Kit/AcUiButtonPrompt.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepad.h"

#include "Input/HittestGrid.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/DrawElements.h"
#include "UObject/Package.h"
#include "Widgets/SVirtualWindow.h"

// #9506: the button picture shows the pad's button after a pad and the key after a keyboard, and takes no room for a
// device it has nothing for.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitButtonPromptTest, "Mattekar.UI.Kit.ButtonPrompt.FollowsDevice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitButtonPromptTest::RunTest(const FString&)
{
	UAcUiButtonPrompt* Prompt = NewObject<UAcUiButtonPrompt>(GetTransientPackage());
	const TSharedRef<SWidget> Slate = Prompt->TakeWidget();
	ON_SCOPE_EXIT { Prompt->ReleaseSlateResources(true); };
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(FVector2D(256.0, 64.0));
	const auto Width = [&Slate]()
	{
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize().X;
	};
	const auto Words = [&]()
	{
		Slate->SlatePrepass(1.0f);
		FHittestGrid Grid;
		FSlateWindowElementList Elements(Window);
		Slate->Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, 0.0, 0.0f),
			FGeometry::MakeRoot(Slate->GetDesiredSize(), FSlateLayoutTransform(1.0f)),
			FSlateRect(0.0f, 0.0f, 256.0f, 64.0f), Elements, 0, FWidgetStyle(), true);
		FString Result;
		for (const FSlateTextElement& Text : Elements.GetUncachedDrawElements().Get<static_cast<uint8>(EElementType::ET_Text)>())
		{
			Result += FString(Text.GetText());
		}
		return Result;
	};

	Prompt->SetKeys(EKeys::Gamepad_FaceButton_Bottom, INVTEXT("Enter"));
	TestEqual(TEXT("the key by default"), Words(), FString(TEXT("Enter")));
	Prompt->ShowFor(EAcInputDevice::Gamepad);
	TestEqual(TEXT("the button once a pad is used"), Words(), FString(TEXT("A")));
	Prompt->ShowFor(EAcInputDevice::MouseKeyboard);
	TestEqual(TEXT("and the key again"), Words(), FString(TEXT("Enter")));

	Prompt->SetKeys(EKeys::Gamepad_FaceButton_Bottom, FText::GetEmpty());
	TestTrue(TEXT("nothing for this device takes no room"), Width() == 0.0);
	Prompt->ShowFor(EAcInputDevice::Gamepad);
	TestTrue(TEXT("until the other is used"), Width() > 0.0);

	for (const AcGamepad::FDefaultButton& Button : AcGamepad::DefaultButtons())
	{
		Prompt->SetKeys(Button.Key, FText::GetEmpty());
		// A key with no picture falls back to its name, which is longer.
		TestTrue(FString::Printf(TEXT("%s has a picture"), *Button.Key.ToString()), Width() > 0.0 && Words().Len() <= 2);
	}
	return true;
}

#endif
