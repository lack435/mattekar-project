#include "AcPreWorldTips.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldTipsTest,
	"Mattekar.UI.PreWorld.Tips",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldTipsTest::RunTest(const FString&)
{
	using AcPreWorldTips::ETip;
	const FName Toggle(TEXT("original_view.toggle"));

	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	TestEqual(TEXT("Modern names both toggle keys"), AcPreWorldTips::DescribeKeys(Modern, Toggle), FString(TEXT("G or F7")));
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	TestEqual(TEXT("Classic names its one toggle key"), AcPreWorldTips::DescribeKeys(Classic, Toggle), FString(TEXT("F7")));

	AcPreWorldTips::FContext Context;
	Context.Bindings = &Classic;
	TestTrue(TEXT("the toggle tip names the player's key"),
		AcPreWorldTips::Describe(ETip::OriginalViewToggle, Context).ToString().StartsWith(TEXT("Press F7 ")));
	Context.bOverScene = true;
	TestEqual(TEXT("over the scene it only informs"), AcPreWorldTips::Describe(ETip::OriginalViewToggle, Context).ToString(),
		FString(TEXT("Press F7 to switch to Original View and back.")));
	Context.bOverScene = false;
	TestTrue(TEXT("the Edit HUD tip names its key"),
		AcPreWorldTips::Describe(ETip::EditHud, Context).ToString().Contains(TEXT(" press Ctrl+H ")));
	TestFalse(TEXT("feedback off leaves its tip out"), AcPreWorldTips::Applicable(Context).Contains(ETip::Feedback));
	Context.bFeedbackAvailable = true;
	TestTrue(TEXT("feedback on offers its tip"), AcPreWorldTips::Applicable(Context).Contains(ETip::Feedback));
	TestEqual(TEXT("with everything on, every tip applies"), AcPreWorldTips::Applicable(Context).Num(),
		static_cast<int32>(ETip::Count));

	const TArray<FText> FirstSteps = AcPreWorldTips::DescribeFirstSteps(Context);
	TestEqual(TEXT("a newcomer's first steps: moving, talking, the town, healing"), FirstSteps.Num(), 4);
	TestTrue(TEXT("with one key for each direction"), FirstSteps[0].ToString().StartsWith(TEXT("Move with W, A, X, D. ")));

	// A player who unbinds the toggle is never told to press a key that does nothing.
	FAcInputBindingSet Unbound = Classic;
	for (const EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		if (FAcInputChord* Chord = Unbound.FindMutable(Toggle, EAcInputBindingDevice::KeyboardMouse, Slot))
		{
			*Chord = FAcInputChord{};
		}
	}
	Context.Bindings = &Unbound;
	TestFalse(TEXT("an unbound toggle leaves its tip out"), AcPreWorldTips::Applicable(Context).Contains(ETip::OriginalViewToggle));
	TestTrue(TEXT("the other tips stay"), AcPreWorldTips::Applicable(Context).Contains(ETip::EditHud));
	Context.Bindings = nullptr;
	Context.bFeedbackAvailable = false;
	TestTrue(TEXT("with no bindings and no feedback only the keyless tip is offered"),
		AcPreWorldTips::Applicable(Context) == TArray<ETip>{ETip::SplitSpellBar});
	TestEqual(TEXT("and the first steps that name no key"), AcPreWorldTips::DescribeFirstSteps(Context).Num(), 2);
	return true;
}

#endif
