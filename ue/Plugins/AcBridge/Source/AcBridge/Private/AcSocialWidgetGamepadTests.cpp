#include "AcSocialWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadPanelTest.h"
#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcUiModelTestAccess.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiListRow.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// #9506: the Social window stepped through by a gamepad.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialGamepadTest, "Mattekar.UI.Social.GamepadSteps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialGamepadTest::RunTest(const FString&)
{
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted window is not stepped through"));
		return true;
	}
	constexpr uint32 PlayerIid = 0x50000001u;
	const auto Member = [](int64 Id, const TCHAR* Name)
	{
		FAcAllegianceMemberValue Value;
		Value.ObjectId = Id;
		Value.Name = Name;
		return Value;
	};
	const auto Fellow = [](int64 Id, const TCHAR* Name, bool bLeader)
	{
		FAcFellowshipMemberValue Value;
		Value.ObjectId = Id;
		Value.Name = Name;
		Value.bLeader = bLeader;
		Value.Level = 40;
		return Value;
	};
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	TArray<uint32> Targeted;
	FAcUiModelTestAccess::SetSocialSelect(*Domain, [&Targeted](uint32 Iid) { Targeted.Add(Iid); });
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, FString(), FAcAllegianceMemberValue(), FAcAllegianceMemberValue(), {});
	const auto Ally = [&Model, &Member]()
	{
		FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"), Member(0x50000401, TEXT("Monarch")),
		Member(0x50000402, TEXT("Patron")), {Member(0x50000410, TEXT("Vassal One")), Member(0x50000411, TEXT("Vassal Two"))});
	};
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
		{Fellow(PlayerIid, TEXT("Test Player"), true), Fellow(0x50000301, TEXT("Archer"), false), Fellow(0x50000302, TEXT("Mage"), false)});
	FAcFriendValue Friend;
	Friend.ObjectId = 0x50000501;
	Friend.Name = TEXT("Friend");
	Friend.bOnline = true;
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend});
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	WindowManager->Present(Social);
	Social->SetSocialDomain(Domain);
	Social->SetSocialOpen(true);
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };

	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const FKey X = EKeys::Gamepad_FaceButton_Left;
	const FKey Down = EKeys::Gamepad_DPad_Down;
	const FKey NextTab = EKeys::Gamepad_RightShoulder;
	const FKey NextPane = EKeys::Gamepad_RightTrigger;
	FAcGamepadPanelTest Pad(Viewport, *Social, {TEXT("SocialAllegiancePrompt"), TEXT("SocialFellowshipPrompt")});
	const auto IsAsked = [&Pad, Social](const TCHAR* Prompt, const TCHAR* Of)
	{
		const UAcUiConfirmation* Asked = Cast<UAcUiConfirmation>(Social->WidgetTree->FindWidget(FName(Prompt)));
		return Asked && Asked->IsPending() && Asked->GetQuestion().ToString().Contains(Of) &&
			Pad.IsOn(Asked->GetCancelButton()->GetCachedWidget());
	};
	const auto Decline = [&Pad, Social](const TCHAR* Prompt)
	{
		Pad.Click(Cast<UAcUiConfirmation>(Social->WidgetTree->FindWidget(FName(Prompt)))->GetCancelButton());
	};

	TestTrue(TEXT("with no allegiance it opens on what there is"), Pad.Focus.GetMark().IsSet());
	Ally();
	Pad.Frames(4);
	TestEqual(TEXT("in one it is on the first of its people"), Pad.On(), FString(TEXT("SocialMonarchRow")));
	TestTrue(TEXT("a monarch who isn't the patron can only be left by the patron"), Pad.Says(X) == TEXT("Target"));
	Pad.Press(Down);
	TestEqual(TEXT("then the patron, past the heading"), Pad.On(), FString(TEXT("SocialPatronRow")));
	Pad.Press(A);
	TestEqual(TEXT("A on the patron goes to Break"), Pad.On(), FString(TEXT("SocialBreak")));
	TestTrue(TEXT("B back to them"), Pad.Focus.LeaveActions());
	Pad.Press(Down);
	Pad.Press(Down);
	TestEqual(TEXT("the second vassal"), Pad.On(), FString(TEXT("SocialVassalRow1")));
	TestTrue(TEXT("stepping over them targets nobody"), Targeted.IsEmpty());
	Pad.Press(X);
	TestTrue(TEXT("X does"), Targeted == TArray<uint32>{0x50000411});
	Pad.Press(A);
	TestEqual(TEXT("A goes to Kick, not to the first button"), Pad.On(), FString(TEXT("SocialKick")));
	Pad.Click(TEXT("SocialKick"));
	TestTrue(TEXT("which asks about them, starting on the answer that keeps them"), IsAsked(TEXT("SocialAllegiancePrompt"), TEXT("Vassal Two")));
	Decline(TEXT("SocialAllegiancePrompt"));
	TestEqual(TEXT("and gives the button back"), Pad.On(), FString(TEXT("SocialKick")));
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"), Member(0x50000401, TEXT("Monarch")),
		Member(0x50000402, TEXT("Patron")), {Member(0x50000411, TEXT("Vassal Two"))});
	Pad.Frames(4);
	TestEqual(TEXT("while they are there, wherever"), Pad.On(), FString(TEXT("SocialKick")));
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"), Member(0x50000401, TEXT("Monarch")),
		Member(0x50000402, TEXT("Patron")), {Member(0x50000410, TEXT("Vassal One"))});
	Pad.Frames(20);
	TestEqual(TEXT("with them gone the mark is on another"), Pad.On(), FString(TEXT("SocialVassalRow0")));

	Pad.Press(NextTab);
	Pad.Frames(4);
	TestTrue(TEXT("the fellowship opens on its first fellow"), Social->GetActiveTab() == 1 && Pad.On() == TEXT("SocialFellowRow0"));
	Pad.Press(Down);
	Pad.Press(A);
	TestEqual(TEXT("A on a fellow goes to what asks first, not to handing on the lead"), Pad.On(), FString(TEXT("SocialDismiss")));
	Pad.Click(TEXT("SocialDismiss"));
	TestTrue(TEXT("which is about the one who was marked"), IsAsked(TEXT("SocialFellowshipPrompt"), TEXT("Archer")));
	Decline(TEXT("SocialFellowshipPrompt"));
	Pad.Focus.LeaveActions();
	Pad.Frames(2);
	TestEqual(TEXT("still on that one"), Pad.On(), FString(TEXT("SocialFellowRow1")));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
		{Fellow(PlayerIid, TEXT("Test Player"), true), Fellow(0x50000302, TEXT("Mage"), false)});
	Pad.Frames(40);
	TestEqual(TEXT("whose row another takes"), Pad.On(), FString(TEXT("SocialFellowRow1")));
	TestTrue(TEXT("and is the selected one"), Cast<UAcUiListRow>(Social->WidgetTree->FindWidget(TEXT("SocialFellowRow1")))->IsSelected());
	TestTrue(TEXT("nothing was targeted on the way"), Targeted.Num() == 1);
	Pad.Press(A);
	Pad.Press(EKeys::Gamepad_DPad_Up);
	Pad.Press(EKeys::Gamepad_DPad_Left);
	TestEqual(TEXT("the lead is handed on by a button over it"), Pad.On(), FString(TEXT("SocialLeader")));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0x50000302u, TEXT("Test Company"),
		{Fellow(PlayerIid, TEXT("Test Player"), false), Fellow(0x50000302, TEXT("Mage"), true)});
	Pad.Frames(40);
	TestEqual(TEXT("handed on, the button is off and the mark back on the fellow"), Pad.On(), FString(TEXT("SocialFellowRow1")));
	Pad.Press(A);
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, FString(), {});
	Pad.Frames(4);
	TestEqual(TEXT("out of the fellowship it is on the name of a new one, not on what makes it"), Pad.On(), FString(TEXT("SocialFellowshipName")));
	const FMargin Room = Pad.Focus.FindMarkRoom(Pad.Scene(), 10.0f);
	TestTrue(TEXT("whose mark is drawn closer where a text and an option touch it"), Room.Top < 4.0f && Room.Bottom < 4.0f);
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {}, TEXT("Archer"));
	Pad.Frames(4);
	TestTrue(TEXT("an invitation is answered first, starting on Decline"), Pad.On() == TEXT("SocialFellowshipDecline") &&
		Pad.Says(EKeys::Gamepad_FaceButton_Right) == TEXT("Decline"));
	Pad.Press(EKeys::Gamepad_DPad_Left);
	TestEqual(TEXT("Accept is beside it"), Pad.On(), FString(TEXT("SocialFellowshipAccept")));
	Pad.Press(Down);
	TestEqual(TEXT("and nothing else is stepped to meanwhile"), Pad.On(), FString(TEXT("SocialFellowshipAccept")));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {});
	Pad.Frames(4);
	TestEqual(TEXT("with it gone the mark is where it was"), Pad.On(), FString(TEXT("SocialFellowshipName")));
	Pad.Press(Down);
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
		{Fellow(PlayerIid, TEXT("Test Player"), true), Fellow(0x50000301, TEXT("Archer"), false)});
	Pad.Frames(4);
	TestTrue(TEXT("and in one again on a fellow"), Pad.On().StartsWith(TEXT("SocialFellowRow")));

	Pad.Press(NextTab);
	Pad.Frames(4);
	TestTrue(TEXT("a friend"), Pad.On() == TEXT("SocialFriendRow0") && Pad.Says(X).IsEmpty());
	Pad.Press(A);
	TestEqual(TEXT("A goes to the tell"), Pad.On(), FString(TEXT("SocialFriendTell")));
	Pad.Focus.LeaveActions();
	Pad.Frames(2);
	Pad.Press(NextPane);
	TestEqual(TEXT("a trigger goes to the name of a new one"), Pad.On(), FString(TEXT("SocialFriendName")));
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {});
	Pad.Frames(20);
	TestEqual(TEXT("where it stays with the last friend gone"), Pad.On(), FString(TEXT("SocialFriendName")));
	Pad.Press(NextTab);
	Pad.Frames(20);
	TestEqual(TEXT("with nobody squelched it opens on whom to"), Pad.On(), FString(TEXT("SocialSquelchName")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
