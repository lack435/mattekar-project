#include "AcSocialWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcSocialDomain.h"
#include "AcSocialModel.h"
#include "AcUiEscape.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiVitalMeter.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/PanelWidget.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WidgetSwitcher.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiSettleTestHelpers.h"

// ADR 0046 P3-10 Social on the kit: the window frame and its four tabs, the pages' kit controls and
// the handler each runs, the members as pooled list rows (a fellow's over its vital meters) whose
// selection shows and clears when its member leaves, and the registry's size as the window's
// minimum. The window is presented on a game viewport overlay the test owns (FHudLayoutTestViewport)
// and shows a model filled through the test access, as bridge snapshots would; clicks broadcast the
// controls' own OnClicked.

namespace AcSocialWidgetTests
{
	constexpr uint32 PlayerIid = 0x50000001u;

	/** Social, presented and open on Domain (null: before any snapshot), and its window manager. */
	UAcSocialWidget* OpenSocial(FAutomationTestBase& Test, FHudLayoutTestViewport& Viewport, UAcSocialDomain* Domain,
		UAcUiWindowManager** OutWindowManager = nullptr)
	{
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		if (OutWindowManager != nullptr)
		{
			*OutWindowManager = WindowManager;
		}
		UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
		if (!Test.TestNotNull(TEXT("the social window is created"), Social))
		{
			return nullptr;
		}
		WindowManager->Present(Social);
		Social->SetSocialDomain(Domain);
		Social->SetSocialOpen(true);
		return Social;
	}

	template <typename WidgetType>
	WidgetType* Find(const UAcSocialWidget& Social, const TCHAR* Name)
	{
		return Cast<WidgetType>(Social.WidgetTree->FindWidget(FName(Name)));
	}

	/** One Escape through the window steps: the label of the step that consumed it. */
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		for (const FAcUiEscapeStep& Step : Steps)
		{
			UObject* Consumer = nullptr;
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu || WindowManager.RunEscapeWindowStep(Step, Consumer))
			{
				return AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}

	/** The rows of a pool the list shows now, by slot name. */
	int32 ShownRows(const UAcSocialWidget& Social, const TCHAR* Prefix)
	{
		int32 Shown = 0;
		for (int32 Slot = 0;; ++Slot)
		{
			const UWidget* Row = Social.WidgetTree->FindWidget(FName(*FString::Printf(TEXT("%s%d"), Prefix, Slot)));
			if (Row == nullptr)
			{
				return Shown;
			}
			// A fellow's row is shown when its slot (the row over its meters) is.
			const UWidget* Shows = Row->GetParent() != nullptr && Row->GetParent()->GetName().StartsWith(
				TEXT("SocialFellowSlot")) ? Row->GetParent() : Row;
			Shown += Shows->IsVisible() ? 1 : 0;
		}
	}

	FAcFriendValue Friend(int64 Id, const TCHAR* Name, bool bOnline)
	{
		FAcFriendValue Value;
		Value.ObjectId = Id;
		Value.Name = Name;
		Value.bOnline = bOnline;
		return Value;
	}

	FAcFellowshipMemberValue Fellow(int64 Id, const TCHAR* Name, int32 Health, int32 MaxHealth, bool bLeader = false)
	{
		FAcFellowshipMemberValue Value;
		Value.ObjectId = Id;
		Value.bLeader = bLeader;
		Value.Name = Name;
		Value.Level = 40;
		Value.XpSharePercent = 25;
		Value.CurrentHealth = Health;
		Value.MaxHealth = MaxHealth;
		Value.CurrentStamina = 100;
		Value.MaxStamina = 200;
		Value.CurrentMana = 0;
		Value.MaxMana = 0;
		return Value;
	}

	FAcAllegianceMemberValue Member(int64 Id, const TCHAR* Title, const TCHAR* Name, int32 Xp = 0)
	{
		FAcAllegianceMemberValue Value;
		Value.ObjectId = Id;
		Value.Title = Title;
		Value.Name = Name;
		Value.XpProduced = Xp;
		return Value;
	}

	FAcSquelchValue Squelch(const TCHAR* Name, bool bAccount)
	{
		FAcSquelchValue Value;
		Value.Name = Name;
		Value.bAccount = bAccount;
		return Value;
	}

	struct FContainer
	{
		const TCHAR* Name;
		TArray<const TCHAR*> Children;
	};

	/** Every container from the window's root down, with its children in order (the lists hold no rows yet). */
	const TArray<FContainer>& Containers()
	{
		static const TArray<FContainer> Value = {
			{ TEXT("SocialRoot"), { TEXT("SocialTabSwitcher") } },
			{ TEXT("SocialTabSwitcher"),
				{ TEXT("AllegiancePage"), TEXT("FellowshipPage"), TEXT("FriendsPage"), TEXT("SquelchPage") } },
			{ TEXT("AllegiancePage"),
				{ TEXT("AllegianceHeading"), TEXT("AllegianceSummary"), TEXT("SocialAllegianceInvite"),
				  TEXT("AllegianceRoster"), TEXT("SocialIgnoreAllegiance"), TEXT("SocialAllegiancePrompt") } },
			{ TEXT("SocialAllegianceInviteContent"),
				{ TEXT("SocialAllegianceInviteText"), TEXT("SocialAllegianceInviteButtons") } },
			{ TEXT("SocialAllegianceInviteButtons"), { TEXT("SocialAllegianceAccept"), TEXT("SocialAllegianceDecline") } },
			{ TEXT("AllegianceRoster"),
				{ TEXT("SocialAllegianceState"), TEXT("SocialMonarchHeader"), TEXT("SocialMonarchRow"),
				  TEXT("SocialPatronHeader"), TEXT("SocialPatronRow"), TEXT("SocialVassalHeader") } },
			{ TEXT("SocialAllegiancePrompt"), { TEXT("AllegianceControls") } },
			{ TEXT("AllegianceControls"), { TEXT("SocialSwear"), TEXT("SocialBreak"), TEXT("SocialKick") } },
			{ TEXT("FellowshipPage"),
				{ TEXT("FellowshipHeading"), TEXT("SocialFellowshipInvite"), TEXT("SocialFellowshipState"),
				  TEXT("FellowshipCreateScroll"), TEXT("FellowshipActiveArea") } },
			{ TEXT("FellowshipCreateScroll"), { TEXT("FellowshipCreateArea") } },
			{ TEXT("SocialFellowshipInviteContent"),
				{ TEXT("SocialFellowshipInviteText"), TEXT("SocialFellowshipInviteButtons") } },
			{ TEXT("SocialFellowshipInviteButtons"), { TEXT("SocialFellowshipAccept"), TEXT("SocialFellowshipDecline") } },
			{ TEXT("FellowshipCreateArea"),
				{ TEXT("FellowshipEmptyHelp"), TEXT("SocialFellowshipName"), TEXT("SocialShareXp"),
				  TEXT("SocialIgnoreFellowship"), TEXT("SocialAutoAccept"), TEXT("SocialShareLoot"),
				  TEXT("SocialCreateFellowship") } },
			{ TEXT("FellowshipActiveArea"),
				{ TEXT("SocialFellowHeader"), TEXT("FellowshipRoster"), TEXT("SocialFellowshipPrompt") } },
			{ TEXT("FellowshipRoster"), {} },
			{ TEXT("SocialFellowshipPrompt"), { TEXT("FellowshipControls") } },
			{ TEXT("FellowshipControls"), { TEXT("FellowshipControls1"), TEXT("FellowshipControls2") } },
			{ TEXT("FellowshipControls1"), { TEXT("SocialLeader"), TEXT("SocialQuit"), TEXT("SocialOpenness") } },
			{ TEXT("FellowshipControls2"), { TEXT("SocialRecruit"), TEXT("SocialDismiss"), TEXT("SocialDisband") } },
			{ TEXT("FriendsPage"),
				{ TEXT("SocialFriendHeader"), TEXT("FriendsRoster"), TEXT("SocialAppearOffline"),
				  TEXT("FriendControls"), TEXT("SocialFriendName"), TEXT("SocialFriendAdd") } },
			{ TEXT("FriendsRoster"), { TEXT("SocialFriendsState") } },
			{ TEXT("FriendControls"), { TEXT("SocialFriendTell"), TEXT("SocialFriendRemove") } },
			{ TEXT("SquelchPage"),
				{ TEXT("SocialSquelchHeader"), TEXT("SquelchRoster"), TEXT("SocialSquelchRemove"),
				  TEXT("SocialSquelchName"), TEXT("SocialSquelchPrompt") } },
			{ TEXT("SquelchRoster"), { TEXT("SocialSquelchState") } },
			{ TEXT("SocialSquelchPrompt"), { TEXT("SquelchControls") } },
			{ TEXT("SquelchControls"), { TEXT("SocialSquelchCharacter"), TEXT("SocialSquelchAccount") } },
		};
		return Value;
	}

	/** A control, its label (a field's placeholder), the handler it runs (none: unbound) and a button's role. */
	struct FControl
	{
		const TCHAR* Name;
		const TCHAR* Label;
		const TCHAR* Handler;
		EAcUiButtonRole Role = EAcUiButtonRole::Secondary;
	};

	const TArray<FControl>& Buttons()
	{
		static const TArray<FControl> Value = {
			{ TEXT("SocialAllegianceAccept"), TEXT("Accept"), TEXT("HandleAllegianceInviteAccept"), EAcUiButtonRole::Primary },
			{ TEXT("SocialAllegianceDecline"), TEXT("Decline"), TEXT("HandleAllegianceInviteDecline") },
			{ TEXT("SocialSwear"), TEXT("Swear"), TEXT("HandleSwear") },
			{ TEXT("SocialBreak"), TEXT("Break"), TEXT("HandleBreak"), EAcUiButtonRole::Destructive },
			{ TEXT("SocialKick"), TEXT("Kick"), TEXT("HandleKick"), EAcUiButtonRole::Destructive },
			{ TEXT("SocialFellowshipAccept"), TEXT("Accept"), TEXT("HandleInviteAccept"), EAcUiButtonRole::Primary },
			{ TEXT("SocialFellowshipDecline"), TEXT("Decline"), TEXT("HandleInviteDecline") },
			{ TEXT("SocialCreateFellowship"), TEXT("Create fellowship"), TEXT("HandleCreate"), EAcUiButtonRole::Primary },
			{ TEXT("SocialLeader"), TEXT("Leader"), TEXT("HandleLeader") },
			{ TEXT("SocialQuit"), TEXT("Quit"), TEXT("HandleQuit"), EAcUiButtonRole::Destructive },
			{ TEXT("SocialOpenness"), TEXT("Open"), TEXT("HandleOpenness") },
			{ TEXT("SocialRecruit"), TEXT("Recruit"), TEXT("HandleRecruit") },
			{ TEXT("SocialDismiss"), TEXT("Dismiss"), TEXT("HandleDismiss"), EAcUiButtonRole::Destructive },
			{ TEXT("SocialDisband"), TEXT("Disband"), TEXT("HandleDisband"), EAcUiButtonRole::Destructive },
			{ TEXT("SocialFriendTell"), TEXT("Send tell"), TEXT("HandleFriendTell") },
			{ TEXT("SocialFriendRemove"), TEXT("Remove"), TEXT("HandleFriendRemove") },
			{ TEXT("SocialFriendAdd"), TEXT("Add"), TEXT("HandleFriendAdd") },
			{ TEXT("SocialSquelchRemove"), TEXT("Remove"), TEXT("HandleSquelchRemove") },
			{ TEXT("SocialSquelchCharacter"), TEXT("Squelch character"), TEXT("HandleSquelchCharacter") },
			{ TEXT("SocialSquelchAccount"), TEXT("Squelch account"), TEXT("HandleSquelchAccount") },
		};
		return Value;
	}

	const TArray<FControl>& CheckBoxes()
	{
		static const TArray<FControl> Value = {
			{ TEXT("SocialIgnoreAllegiance"), TEXT("Ignore allegiance requests"), TEXT("HandleIgnoreAllegianceChanged") },
			{ TEXT("SocialShareXp"), TEXT("Share fellowship experience and luminance"), TEXT("HandleShareXpChanged") },
			{ TEXT("SocialIgnoreFellowship"), TEXT("Ignore fellowship requests"), TEXT("HandleIgnoreFellowshipChanged") },
			{ TEXT("SocialAutoAccept"), TEXT("Automatically accept fellowship requests"), TEXT("HandleAutoAcceptChanged") },
			{ TEXT("SocialShareLoot"), TEXT("Share fellowship loot"), TEXT("HandleShareLootChanged") },
			{ TEXT("SocialAppearOffline"), TEXT("Appear offline"), TEXT("HandleAppearOfflineChanged") },
		};
		return Value;
	}

	const TArray<FControl>& Fields()
	{
		static const TArray<FControl> Value = {
			{ TEXT("SocialFellowshipName"), TEXT("Fellowship name"), nullptr },
			{ TEXT("SocialFriendName"), TEXT("Friend name"), nullptr },
			{ TEXT("SocialSquelchName"), TEXT("Character name"), TEXT("HandleSquelchNameChanged") },
		};
		return Value;
	}
}

// The window as built, before any snapshot: the frame with its title and four tabs, every page's
// containers and kit controls in order, their labels, and the handler each control runs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetBuildsAllTabsTest,
	"Mattekar.UI.Social.BuildsAllTabs",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetBuildsAllTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, nullptr);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UAcUiWindowFrame* Frame = Social->GetWindowFrame();
	if (!TestNotNull(TEXT("the window adopted its frame"), Frame))
	{
		return false;
	}
	TestEqual(TEXT("the frame's title"), Frame->GetTitle().ToString(), FString(TEXT("Social")));
	TArray<FString> Tabs;
	for (const FText& Label : Frame->GetTabStrip()->GetLabels())
	{
		Tabs.Add(Label.ToString());
	}
	TestEqual(TEXT("the frame's tabs"), FString::Join(Tabs, TEXT(", ")),
		FString(TEXT("Allegiance, Fellowship, Friends, Squelch")));

	UWidgetTree& Tree = *Social->WidgetTree;
	for (const FContainer& Container : Containers())
	{
		const UPanelWidget* Panel = Cast<UPanelWidget>(Tree.FindWidget(Container.Name));
		if (!TestNotNull(*FString::Printf(TEXT("%s is built"), Container.Name), Panel))
		{
			continue;
		}
		TArray<FString> Actual;
		for (int32 Index = 0; Index < Panel->GetChildrenCount(); ++Index)
		{
			Actual.Add(Panel->GetChildAt(Index)->GetName());
		}
		TArray<FString> Expected;
		for (const TCHAR* Child : Container.Children)
		{
			Expected.Add(Child);
		}
		TestEqual(*FString::Printf(TEXT("%s's children, in order"), Container.Name),
			FString::Join(Actual, TEXT(", ")), FString::Join(Expected, TEXT(", ")));
	}

	for (const FControl& Control : Buttons())
	{
		const UAcUiButton* Button = Find<UAcUiButton>(*Social, Control.Name);
		if (!TestNotNull(*FString::Printf(TEXT("%s is a kit button"), Control.Name), Button))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s's label"), Control.Name), Button->GetLabel().ToString(), FString(Control.Label));
		TestTrue(*FString::Printf(TEXT("%s's role"), Control.Name), Button->GetRole() == Control.Role);
		TestTrue(*FString::Printf(TEXT("%s runs %s"), Control.Name, Control.Handler),
			Button->OnClicked.Contains(Social, FName(Control.Handler)));
	}
	for (const FControl& Control : CheckBoxes())
	{
		const UAcUiCheckBox* Check = Find<UAcUiCheckBox>(*Social, Control.Name);
		if (!TestNotNull(*FString::Printf(TEXT("%s is a kit check box"), Control.Name), Check))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s's label"), Control.Name), Check->GetLabel().ToString(), FString(Control.Label));
		TestTrue(*FString::Printf(TEXT("%s runs %s"), Control.Name, Control.Handler),
			Check->OnCheckStateChanged.Contains(Social, FName(Control.Handler)));
	}
	for (const FControl& Control : Fields())
	{
		const UAcUiTextField* Field = Find<UAcUiTextField>(*Social, Control.Name);
		if (!TestNotNull(*FString::Printf(TEXT("%s is a kit text field"), Control.Name), Field))
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s's placeholder"), Control.Name), Field->GetPlaceholder().ToString(),
			FString(Control.Label));
		TestTrue(*FString::Printf(TEXT("%s is a name field, not a search"), Control.Name),
			Field->GetRole() == EAcUiTextFieldRole::Entry);
		if (Control.Handler != nullptr)
		{
			TestTrue(*FString::Printf(TEXT("%s runs %s"), Control.Name, Control.Handler),
				Field->OnTextChanged.Contains(Social, FName(Control.Handler)));
		}
		else
		{
			TestFalse(*FString::Printf(TEXT("%s runs nothing as it is typed in"), Control.Name),
				Field->OnTextChanged.IsBound());
		}
	}
	return true;
}

// The frame's tabs and the pages move together, however the tab changes: a click on a tab shows its
// page, ShowSocialTab's path (SetActiveTabForVerification) marks its tab, out-of-range tabs clamp,
// and a tab asked for before the window is built is the one it opens on.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetTabFollowsShowTabTest,
	"Mattekar.UI.Social.TabFollowsShowTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetTabFollowsShowTabTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, nullptr);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UWidgetSwitcher* Switcher = Find<UWidgetSwitcher>(*Social, TEXT("SocialTabSwitcher"));
	UAcUiTabStrip* Strip = Social->GetWindowFrame() != nullptr ? Social->GetWindowFrame()->GetTabStrip() : nullptr;
	if (!TestTrue(TEXT("the pages and the tabs are built"), Switcher != nullptr && Strip != nullptr))
	{
		return false;
	}
	const auto Shows = [this, Social, Switcher, Strip](int32 Tab, const TCHAR* Page, const TCHAR* When)
	{
		const UWidget* Active = Switcher->GetActiveWidget();
		TestEqual(FString::Printf(TEXT("%s: the page"), When), Active != nullptr ? Active->GetName() : FString(),
			FString(Page));
		TestEqual(FString::Printf(TEXT("%s: the marked tab"), When), Strip->GetSelectedIndex(), Tab);
		TestEqual(FString::Printf(TEXT("%s: the window's tab"), When), Social->GetActiveTab(), Tab);
	};
	Shows(0, TEXT("AllegiancePage"), TEXT("opened"));
	UButton* FriendsTab = Strip->GetTabButton(2);
	if (TestNotNull(TEXT("the Friends tab is built"), FriendsTab))
	{
		FriendsTab->OnClicked.Broadcast();
		Shows(2, TEXT("FriendsPage"), TEXT("a click on Friends"));
	}
	Social->SetActiveTabForVerification(3);
	Shows(3, TEXT("SquelchPage"), TEXT("ShowSocialTab 3"));
	Social->SetActiveTabForVerification(1);
	Shows(1, TEXT("FellowshipPage"), TEXT("ShowSocialTab 1"));
	Social->SetActiveTabForVerification(7);
	Shows(3, TEXT("SquelchPage"), TEXT("a tab past the last"));
	Social->SetActiveTabForVerification(-2);
	Shows(0, TEXT("AllegiancePage"), TEXT("a tab before the first"));

	UAcSocialWidget* Early = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestNotNull(TEXT("a second window is created"), Early))
	{
		return false;
	}
	ON_SCOPE_EXIT { Early->RemoveFromParent(); };
	Early->SetActiveTabForVerification(2);
	NewObject<UAcUiWindowManager>()->Present(Early);
	const UWidgetSwitcher* EarlySwitcher = Find<UWidgetSwitcher>(*Early, TEXT("SocialTabSwitcher"));
	TestTrue(TEXT("a tab asked for before the build is the page it opens on"),
		EarlySwitcher != nullptr && EarlySwitcher->GetActiveWidgetIndex() == 2 &&
		Early->GetWindowFrame() != nullptr && Early->GetWindowFrame()->GetTabStrip()->GetSelectedIndex() == 2);
	return true;
}

// Each list's rows: the member the player clicks shows the selection plate (and only that row), the
// actions for a selected member follow it, and once the member leaves the list the selection clears
// and the pooled row past the list collapses. A fellow's row shows the fellow's vitals under it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetSelectionTest,
	"Mattekar.UI.Social.SelectionVisibleAndCleared",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetSelectionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000501, TEXT("Friend One"), true),
		Friend(0x50000502, TEXT("Friend Two"), false), Friend(0x50000503, TEXT("Friend Three"), true)});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(TEXT("Spammer"), false),
		Squelch(TEXT("Account Spammer"), true)});
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
		{Fellow(PlayerIid, TEXT("Test Player"), 100, 100, true), Fellow(0x50000301, TEXT("Fellow Archer"), 61, 140)});
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310), Member(0x50000411, TEXT("Squire"), TEXT("Vassal Two"), 1250)});
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };

	// Friends: the rows, a click, the actions, and the friend leaving.
	TestEqual(TEXT("three friends, three rows"), ShownRows(*Social, TEXT("SocialFriendRow")), 3);
	UAcUiListRow* FriendTwo = Find<UAcUiListRow>(*Social, TEXT("SocialFriendRow1"));
	UAcUiButton* Tell = Find<UAcUiButton>(*Social, TEXT("SocialFriendTell"));
	UAcUiButton* Remove = Find<UAcUiButton>(*Social, TEXT("SocialFriendRemove"));
	if (!TestTrue(TEXT("the friend rows and actions are built"), FriendTwo && Tell && Remove))
	{
		return false;
	}
	TestEqual(TEXT("a friend row names the friend"), FriendTwo->GetCellText(0).ToString(), FString(TEXT("Friend Two")));
	TestEqual(TEXT("and says whether they are online"), FriendTwo->GetCellText(1).ToString(), FString(TEXT("Offline")));
	TestTrue(TEXT("offline is muted"), FriendTwo->GetCellTone(1) == EAcUiTone::Muted);
	TestFalse(TEXT("before a click, no row is selected"), FriendTwo->IsSelected());
	TestFalse(TEXT("and there is no friend to remove"), Remove->GetIsEnabled());
	FriendTwo->OnClicked.Broadcast();
	TestTrue(TEXT("the clicked friend's row is selected"), FriendTwo->IsSelected());
	TestFalse(TEXT("the others are not"), Find<UAcUiListRow>(*Social, TEXT("SocialFriendRow0"))->IsSelected());
	TestTrue(TEXT("the selected friend can be removed"), Remove->GetIsEnabled());
	TestFalse(TEXT("but not sent a tell while offline"), Tell->GetIsEnabled());
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000501, TEXT("Friend One"), true),
		Friend(0x50000503, TEXT("Friend Three"), true)});
	TestEqual(TEXT("a friend leaves: two rows"), ShownRows(*Social, TEXT("SocialFriendRow")), 2);
	TestFalse(TEXT("the pooled third row is collapsed"),
		Find<UAcUiListRow>(*Social, TEXT("SocialFriendRow2"))->IsVisible());
	TestFalse(TEXT("no row is selected once the selected friend left"),
		Find<UAcUiListRow>(*Social, TEXT("SocialFriendRow0"))->IsSelected() ||
		Find<UAcUiListRow>(*Social, TEXT("SocialFriendRow1"))->IsSelected());
	TestFalse(TEXT("and there is no friend to remove"), Remove->GetIsEnabled());

	// Squelches: selected by name.
	UAcUiListRow* Spammer = Find<UAcUiListRow>(*Social, TEXT("SocialSquelchRow0"));
	UAcUiButton* Unsquelch = Find<UAcUiButton>(*Social, TEXT("SocialSquelchRemove"));
	if (TestTrue(TEXT("the squelch rows are built"), Spammer && Unsquelch))
	{
		TestEqual(TEXT("an account squelch says so"),
			Find<UAcUiListRow>(*Social, TEXT("SocialSquelchRow1"))->GetCellText(1).ToString(), FString(TEXT("Account")));
		Spammer->OnClicked.Broadcast();
		TestTrue(TEXT("the clicked squelch is selected"), Spammer->IsSelected());
		TestTrue(TEXT("and can be removed"), Unsquelch->GetIsEnabled());
		FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(TEXT("Account Spammer"), true)});
		TestFalse(TEXT("a removed squelch leaves no selection"), Find<UAcUiListRow>(*Social,
			TEXT("SocialSquelchRow0"))->IsSelected());
		TestFalse(TEXT("nor anything to remove"), Unsquelch->GetIsEnabled());
	}

	// Fellows: the player leads, so a selected fellow can be dismissed; the row's meters show its vitals.
	UAcUiListRow* Archer = Find<UAcUiListRow>(*Social, TEXT("SocialFellowRow1"));
	UAcUiVitalMeter* ArcherHealth = Find<UAcUiVitalMeter>(*Social, TEXT("SocialFellowHealth1"));
	UAcUiVitalMeter* ArcherMana = Find<UAcUiVitalMeter>(*Social, TEXT("SocialFellowMana1"));
	UAcUiButton* Dismiss = Find<UAcUiButton>(*Social, TEXT("SocialDismiss"));
	if (TestTrue(TEXT("the fellow rows, meters and Dismiss are built"), Archer && ArcherHealth && ArcherMana && Dismiss))
	{
		TestEqual(TEXT("two fellows, two rows"), ShownRows(*Social, TEXT("SocialFellowRow")), 2);
		TestTrue(TEXT("the leader is marked"), Find<UAcUiListRow>(*Social, TEXT("SocialFellowRow0"))->GetCellText(0)
			.ToString().Contains(TEXT("Leader")));
		TestTrue(TEXT("a fellow's health meter shows its health"), ArcherHealth->GetVital() == EAcUiVital::Health &&
			ArcherHealth->GetCurrent() == 61 && ArcherHealth->GetMaximum() == 140 &&
			FMath::IsNearlyEqual(ArcherHealth->GetPercent(), 61.0f / 140.0f));
		TestTrue(TEXT("an unknown maximum shows an empty meter"), ArcherMana->GetVital() == EAcUiVital::Mana &&
			FMath::IsNearlyZero(ArcherMana->GetPercent()));
		TestFalse(TEXT("no fellow selected: nobody to dismiss"), Dismiss->GetIsEnabled());
		Archer->OnClicked.Broadcast();
		TestTrue(TEXT("the clicked fellow is selected"), Archer->IsSelected());
		TestTrue(TEXT("and can be dismissed by the leader"), Dismiss->GetIsEnabled());
		FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
			{Fellow(PlayerIid, TEXT("Test Player"), 100, 100, true)});
		TestEqual(TEXT("the fellow leaves: one row"), ShownRows(*Social, TEXT("SocialFellowRow")), 1);
		TestFalse(TEXT("its selection went with it"), Archer->IsSelected());
		TestFalse(TEXT("and Dismiss has nobody"), Dismiss->GetIsEnabled());
	}

	// Vassals: under the monarch and patron lines, a selected vassal can be kicked.
	UAcUiListRow* VassalTwo = Find<UAcUiListRow>(*Social, TEXT("SocialVassalRow1"));
	UAcUiButton* Kick = Find<UAcUiButton>(*Social, TEXT("SocialKick"));
	if (TestTrue(TEXT("the vassal rows and Kick are built"), VassalTwo && Kick))
	{
		TestEqual(TEXT("a vassal row gives title and name"), VassalTwo->GetCellText(0).ToString(),
			FString(TEXT("Squire Vassal Two")));
		TestEqual(TEXT("and the experience it produced, grouped"), VassalTwo->GetCellText(1).ToString(),
			FText::AsNumber(1250).ToString());
		const UAcUiListRow* Patron = Find<UAcUiListRow>(*Social, TEXT("SocialPatronRow"));
		TestTrue(TEXT("the patron's row names the patron"), Patron != nullptr && Patron->IsVisible() &&
			Patron->GetCellText(0).ToString().Contains(TEXT("Test Patron")));
		const UAcUiListRow* Monarch = Find<UAcUiListRow>(*Social, TEXT("SocialMonarchRow"));
		TestTrue(TEXT("and the monarch's row the monarch"), Monarch != nullptr && Monarch->IsVisible() &&
			Monarch->GetCellText(0).ToString().Contains(TEXT("Test Monarch")));
		VassalTwo->OnClicked.Broadcast();
		TestTrue(TEXT("the clicked vassal is selected"), VassalTwo->IsSelected());
		TestTrue(TEXT("and can be kicked"), Kick->GetIsEnabled());
		FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
			Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
			{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)});
		TestFalse(TEXT("a vassal who left leaves no selection"), VassalTwo->IsVisible() || VassalTwo->IsSelected());
		TestFalse(TEXT("nor anyone to kick"), Kick->GetIsEnabled());
	}
	return true;
}

// The registry's size is the window's default and its minimum: it opens at 430x570, its frame shows a
// grip, and a resize stops there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetResizableTest,
	"Mattekar.UI.Social.ResizableAtRegistryMinimum",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetResizableTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(TEXT("Social"));
	if (!TestNotNull(TEXT("Social has a registry row"), Descriptor))
	{
		return false;
	}
	TestTrue(TEXT("its default size is 430x570"), Descriptor->DefaultSize.Equals(FVector2D(430.0, 570.0)));
	TestTrue(TEXT("and so is its minimum"), Descriptor->MinSize.Equals(FVector2D(430.0, 570.0)));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted resize checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, nullptr);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("Social is resizable"), Social->GetHudPanelDiagnostics().bResizable);
	TestTrue(FString::Printf(TEXT("at its registry size (%s)"), *Size.ToString()),
		Social->GetResizableSize(Size) && Size.Equals(Descriptor->DefaultSize, 0.5));
	FAcHudPanelResizeFacts Facts;
	TSharedPtr<SWidget> Target;
	if (TestTrue(TEXT("its frame shows a grip"), Social->FindLayoutResizePoint(Facts, Target)))
	{
		TestTrue(FString::Printf(TEXT("a resize stops at the registry minimum (%s)"), *Facts.MinimumSize.ToString()),
			Facts.MinimumSize.Equals(Descriptor->MinSize, 0.5));
	}
	return true;
}

// At its registry size, on every tab, with and without a fellowship, and at Text Scale 1 and 1.5, no
// text Social shows is cut off: its sentences and runtime names wrap, a button's label shrinks to fit
// its share of a row of buttons (the kit's label-fit rule), and a list cell too long for its column ends in its ellipsis (the text check's
// overflow, which layout_check reports as content_overflow).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetNothingCutOffTest,
	"Mattekar.UI.Social.NothingCutOffAtLargeText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetNothingCutOffTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted text checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	// The longest names the protocol carries (32 characters) beside ordinary ones.
	const TCHAR* const Long = TEXT("WMWMWMWMWMWMWMWMWMWMWMWMWMWMWMWM");
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000501, Long, true),
		Friend(0x50000502, TEXT("Synthetic Rival"), false)});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(Long, true), Squelch(TEXT("Spammer"), false)});
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, Long, Member(0x50000401, TEXT("Lord"), Long),
		Member(0x50000402, TEXT("Baron"), TEXT("Synthetic Patron")),
		{Member(0x50000410, Long, Long, 2147483647), Member(0x50000411, TEXT("Squire"), TEXT("Synthetic Page"), 45)});
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, FString(), {});
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	const auto Check = [this, Social, &Viewport](const TCHAR* When)
	{
		for (const float Scale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(Scale);
			for (int32 Tab = 0; Tab < 4; ++Tab)
			{
				Social->SetActiveTabForVerification(Tab);
				for (int32 Frame = 0; Frame < 3; ++Frame)
				{
					PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
				}
				TArray<FAcUiTextRun> Runs;
				bool bTruncated = false;
				if (const TSharedPtr<SWidget> Slate = Social->GetCachedWidget())
				{
					AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
				}
				for (const FAcUiTextRun& Run : Runs)
				{
					TestEqual(FString::Printf(TEXT("%s, Text Scale %.1f, tab %d: '%s' is not cut off"), When, Scale, Tab,
						*Run.Text), Run.OverflowPx, 0);
				}
			}
		}
	};
	Check(TEXT("no fellowship"));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, Long,
		{Fellow(PlayerIid, Long, 100, 100, true), Fellow(0x50000301, TEXT("Synthetic Archer"), 61, 140)});
	Check(TEXT("in a fellowship"));
	return true;
}

namespace AcSocialWidgetTests
{
	/** A Social model with a fellowship the player leads, an allegiance with a patron and vassals, friends and squelches. */
	UAcSocialDomain* PopulatedDomain()
	{
		UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
		UAcSocialModel& Model = *Domain->GetModel();
		FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000501, TEXT("Friend One"), true),
			Friend(0x50000502, TEXT("Friend Two"), false)});
		FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(TEXT("Spammer"), false)});
		FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Test Company"),
			{Fellow(PlayerIid, TEXT("Test Player"), 100, 100, true), Fellow(0x50000301, TEXT("Fellow Archer"), 61, 140)});
		FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
			Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
			{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)});
		return Domain;
	}

	FString StatusOf(const UAcSocialWidget& Social)
	{
		return Social.GetWindowFrame() != nullptr ? Social.GetWindowFrame()->GetStatus().ToString() : FString();
	}
}

// What the player starts and cannot take back asks first, in place of its controls: Break and Kick
// (Swear too, which needs a player selected in the world), Quit, Dismiss, Disband and Squelch account.
// A question names whom it is about, and only a yes sends anything; Remove (a friend, a squelch) and
// Squelch character are sent at once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetDestructiveActionsTest,
	"Mattekar.UI.Social.DestructiveActionsConfirm",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetDestructiveActionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, PopulatedDomain());
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UAcUiConfirmation* Allegiance = Find<UAcUiConfirmation>(*Social, TEXT("SocialAllegiancePrompt"));
	UAcUiConfirmation* Fellowship = Find<UAcUiConfirmation>(*Social, TEXT("SocialFellowshipPrompt"));
	UAcUiConfirmation* Squelch = Find<UAcUiConfirmation>(*Social, TEXT("SocialSquelchPrompt"));
	if (!TestTrue(TEXT("the three questions are built"), Allegiance && Fellowship && Squelch))
	{
		return false;
	}
	const auto Click = [Social](const TCHAR* Name)
	{
		if (UAcUiButton* Button = Find<UAcUiButton>(*Social, Name))
		{
			Button->OnClicked.Broadcast();
		}
	};
	const auto Asks = [this](UAcUiConfirmation& Prompt, const TCHAR* What, const TCHAR* Names, EAcUiButtonRole Role)
	{
		TestTrue(FString::Printf(TEXT("%s asks first"), What), Prompt.IsPending());
		TestTrue(FString::Printf(TEXT("%s's question names %s ('%s')"), What, Names, *Prompt.GetQuestion().ToString()),
			Prompt.GetQuestion().ToString().Contains(Names));
		TestTrue(FString::Printf(TEXT("%s's answer is in its role"), What), Prompt.GetConfirmButton() != nullptr &&
			Prompt.GetConfirmButton()->GetRole() == Role);
		Prompt.Dismiss();
		TestFalse(FString::Printf(TEXT("%s's question is put back by no"), What), Prompt.IsPending());
	};
	Click(TEXT("SocialBreak"));
	Asks(*Allegiance, TEXT("Break"), TEXT("Test Patron"), EAcUiButtonRole::Destructive);
	if (UAcUiListRow* Vassal = Find<UAcUiListRow>(*Social, TEXT("SocialVassalRow0")))
	{
		Vassal->OnClicked.Broadcast();
	}
	Click(TEXT("SocialKick"));
	Asks(*Allegiance, TEXT("Kick"), TEXT("Vassal One"), EAcUiButtonRole::Destructive);
	Click(TEXT("SocialQuit"));
	Asks(*Fellowship, TEXT("Quit"), TEXT("fellowship"), EAcUiButtonRole::Destructive);
	if (UAcUiListRow* Archer = Find<UAcUiListRow>(*Social, TEXT("SocialFellowRow1")))
	{
		Archer->OnClicked.Broadcast();
	}
	Click(TEXT("SocialDismiss"));
	Asks(*Fellowship, TEXT("Dismiss"), TEXT("Fellow Archer"), EAcUiButtonRole::Destructive);
	Click(TEXT("SocialDisband"));
	Asks(*Fellowship, TEXT("Disband"), TEXT("fellowship"), EAcUiButtonRole::Destructive);
	if (UAcUiTextField* Name = Find<UAcUiTextField>(*Social, TEXT("SocialSquelchName")))
	{
		Name->SetText(FText::FromString(TEXT("Loud Neighbour")));
		Name->OnTextChanged.Broadcast(Name->GetText());
	}
	Click(TEXT("SocialSquelchAccount"));
	TestTrue(TEXT("Squelch account names the account's character"), Squelch->IsPending() &&
		Squelch->GetPayload().Text == TEXT("Loud Neighbour"));
	Squelch->Dismiss();

	// Nothing is asked of Remove or of Squelch character, and a question about a member who left is withdrawn.
	for (const TCHAR* Unasked : {TEXT("SocialFriendRemove"), TEXT("SocialSquelchRemove"), TEXT("SocialSquelchCharacter")})
	{
		Click(Unasked);
		TestFalse(FString::Printf(TEXT("%s asks nothing"), Unasked),
			Allegiance->IsPending() || Fellowship->IsPending() || Squelch->IsPending());
	}
	Click(TEXT("SocialKick"));
	TestTrue(TEXT("Kick asks again"), Allegiance->IsPending());
	if (UAcUiListRow* Vassal = Find<UAcUiListRow>(*Social, TEXT("SocialVassalRow0")))
	{
		Vassal->OnClicked.Broadcast();
	}
	TestFalse(TEXT("choosing a vassal again withdraws a question about the last"), Allegiance->IsPending());
	TestTrue(TEXT("tooling reaches an answer"), AcUiKitChrome::Resolve(*Social->WidgetTree, Social->GetWindowFrame(),
		TEXT("SocialFellowshipPrompt/Confirm")) == Fellowship->GetConfirmButton());
	return true;
}

// A question waits for its answer before the window closes: the first Escape answers it no and keeps
// Social open; the next Escape closes Social.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetConfirmEscapeTest,
	"Mattekar.UI.Social.AllegianceConfirmEscapeFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetConfirmEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, PopulatedDomain(), &WindowManager);
	if (Social == nullptr || !TestNotNull(TEXT("the window manager"), WindowManager))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Social, TEXT("SocialAllegiancePrompt"));
	UAcUiButton* Break = Find<UAcUiButton>(*Social, TEXT("SocialBreak"));
	if (!TestTrue(TEXT("Break and its question are built"), Prompt && Break))
	{
		return false;
	}
	Break->OnClicked.Broadcast();
	TestTrue(TEXT("Break asks"), Prompt->IsPending());
	TestEqual(TEXT("the first Escape answers the question"), PressEscape(*WindowManager),
		FString(TEXT("Social (dismiss)")));
	TestTrue(TEXT("no, and Social stays open"), !Prompt->IsPending() && Social->IsSocialOpen());
	TestEqual(TEXT("the next Escape closes Social"), PressEscape(*WindowManager), FString(TEXT("Social (dismiss)")));
	TestFalse(TEXT("closed"), Social->IsSocialOpen());
	return true;
}

// A request that arrives while Social is open waits inline on its tab with Accept and Decline and marks
// its tab; it takes no keyboard claim, so Enter still reaches chat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetIncomingInviteTest,
	"Mattekar.UI.Social.IncomingInviteNeverTakesEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetIncomingInviteTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcSocialDomain* Domain = PopulatedDomain();
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain, &WindowManager);
	if (Social == nullptr || !TestNotNull(TEXT("the window manager"), WindowManager))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UAcUiTabStrip* Strip = Social->GetWindowFrame()->GetTabStrip();
	UWidget* AllegianceInvite = Social->WidgetTree->FindWidget(TEXT("SocialAllegianceInvite"));
	UWidget* FellowshipInvite = Social->WidgetTree->FindWidget(TEXT("SocialFellowshipInvite"));
	if (!TestTrue(TEXT("the invite plates are built"), AllegianceInvite && FellowshipInvite))
	{
		return false;
	}
	TestFalse(TEXT("no request, no plate"), AllegianceInvite->IsVisible() || FellowshipInvite->IsVisible());
	TestFalse(TEXT("and no alert"), Strip->IsTabAlerted(0) || Strip->IsTabAlerted(1));
	UAcSocialModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)}, TEXT("Eager Recruit"));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {}, TEXT("Friendly Leader"));
	TestTrue(TEXT("the allegiance request waits on its tab"), AllegianceInvite->IsVisible() &&
		Find<UTextBlock>(*Social, TEXT("SocialAllegianceInviteText"))->GetText().ToString().Contains(TEXT("Eager Recruit")));
	TestTrue(TEXT("and the fellowship invite on its tab"), FellowshipInvite->IsVisible() &&
		Find<UTextBlock>(*Social, TEXT("SocialFellowshipInviteText"))->GetText().ToString().Contains(TEXT("Friendly Leader")));
	TestTrue(TEXT("each tab is marked"), Strip->IsTabAlerted(0) && Strip->IsTabAlerted(1));
	TestFalse(TEXT("the others are not"), Strip->IsTabAlerted(2) || Strip->IsTabAlerted(3));
	TestTrue(TEXT("neither takes the keyboard, held or waiting, so Enter still opens chat"),
		WindowManager->GetKeyboardClaimOwner() == nullptr && WindowManager->GetKeyboardClaimRequestScope(Social) == nullptr);
	TestTrue(TEXT("Accept and Decline are kit buttons on the plate"),
		Find<UAcUiButton>(*Social, TEXT("SocialAllegianceAccept")) != nullptr &&
		Find<UAcUiButton>(*Social, TEXT("SocialFellowshipDecline")) != nullptr);
	TestEqual(TEXT("Escape still closes Social in one press (the request stays)"), PressEscape(*WindowManager),
		FString(TEXT("Social (dismiss)")));
	TestTrue(TEXT("closed, the request still marked"), !Social->IsSocialOpen() && Strip->IsTabAlerted(0));
	return true;
}

// A question stands only while its answer would do what it says: leaving its tab puts it back (it would
// hold the keyboard unseen), and so does the one it names changing (a new patron is not the one the player
// agreed to leave), closing the window, or an operation starting.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetStaleQuestionsTest,
	"Mattekar.UI.Social.StaleQuestionsWithdrawn",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetStaleQuestionsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = nullptr;
	UAcSocialDomain* Domain = PopulatedDomain();
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain, &WindowManager);
	if (Social == nullptr || !TestNotNull(TEXT("the window manager"), WindowManager))
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	UAcUiConfirmation* Allegiance = Find<UAcUiConfirmation>(*Social, TEXT("SocialAllegiancePrompt"));
	UAcUiConfirmation* Fellowship = Find<UAcUiConfirmation>(*Social, TEXT("SocialFellowshipPrompt"));
	UAcUiButton* Break = Find<UAcUiButton>(*Social, TEXT("SocialBreak"));
	UAcUiButton* Disband = Find<UAcUiButton>(*Social, TEXT("SocialDisband"));
	if (!TestTrue(TEXT("the questions and their buttons are built"), Allegiance && Fellowship && Break && Disband))
	{
		return false;
	}
	UAcSocialModel& Model = *Domain->GetModel();

	// Another tab: the question goes, and with it its claim on the keyboard (a preview world refuses
	// the claim itself; Kit.Confirmation.AnswerReleasesOnlyItsOwnClaim covers its release).
	Social->SetActiveTabForVerification(1);
	Disband->OnClicked.Broadcast();
	TestTrue(TEXT("Disband asks"), Fellowship->IsPending());
	Social->SetActiveTabForVerification(1);
	TestTrue(TEXT("showing the same tab again keeps it"), Fellowship->IsPending());
	Social->SetActiveTabForVerification(2);
	TestFalse(TEXT("leaving the tab puts it back"), Fellowship->IsPending());
	TestTrue(TEXT("nothing holds the keyboard"), WindowManager->GetKeyboardClaimOwner() == nullptr &&
		WindowManager->GetKeyboardClaimRequestScope(Social) == nullptr);

	// A new patron: the question named the old one.
	Social->SetActiveTabForVerification(0);
	Break->OnClicked.Broadcast();
	TestTrue(TEXT("Break asks about the patron"), Allegiance->IsPending() &&
		Allegiance->GetQuestion().ToString().Contains(TEXT("Test Patron")));
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)});
	TestTrue(TEXT("the same patron again keeps it"), Allegiance->IsPending());
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000403, TEXT("Baron"), TEXT("Other Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)});
	TestFalse(TEXT("another patron puts it back"), Allegiance->IsPending());

	// Closed by its title bar (the window manager runs Social's close, as the domain's toggle does): the
	// question is answered no, and reopening asks nothing.
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Social](FAcUiControlOutcome& Outcome)
	{
		Social->SetSocialOpen(false);
		Outcome.Via = TEXT("test close hook");
		return true;
	};
	WindowManager->RegisterWindowHooks(TEXT("Social"), MoveTemp(Hooks));
	Break->OnClicked.Broadcast();
	TestTrue(TEXT("Break asks about the new patron"), Allegiance->IsPending() &&
		Allegiance->GetQuestion().ToString().Contains(TEXT("Other Patron")));
	Social->GetWindowFrame()->GetCloseButton()->OnClicked.Broadcast();
	TestFalse(TEXT("the title bar's close answers it no"), Social->IsSocialOpen() || Allegiance->IsPending());
	Social->SetSocialOpen(true);
	TestFalse(TEXT("reopened, Social asks nothing"), Allegiance->IsPending());

	// An operation under way.
	Break->OnClicked.Broadcast();
	TestTrue(TEXT("Break asks again"), Allegiance->IsPending());
	FAcUiModelTestAccess::SetSocialOperation(Model, EAcSocialOperationStatus::Pending, TEXT("Waiting for the server..."));
	TestFalse(TEXT("an operation under way puts it back"), Allegiance->IsPending());
	return true;
}

// Each list says why it shows nothing: not available (the game has not sent it), or empty (with what to
// do about it); a list with rows shows its column header and no state block.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetEmptyStatesTest,
	"Mattekar.UI.Social.EmptyStates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetEmptyStatesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	const auto State = [Social](const TCHAR* Name) { return Find<UAcUiStateBlock>(*Social, Name); };
	const auto Expect = [this, &State](const TCHAR* Name, bool bShown, EAcUiStateKind Kind, const TCHAR* When)
	{
		const UAcUiStateBlock* Block = State(Name);
		if (!TestNotNull(FString::Printf(TEXT("%s is built"), Name), Block))
		{
			return;
		}
		TestEqual(FString::Printf(TEXT("%s: %s shown"), When, Name), Block->IsVisible(), bShown);
		if (bShown)
		{
			TestTrue(FString::Printf(TEXT("%s: %s says %s"), When, Name, *Block->GetTitle().ToString()),
				Block->GetKind() == Kind && !Block->GetTitle().IsEmpty() && !Block->GetDetail().IsEmpty());
		}
	};
	// Before anything arrives, every family is not available.
	UAcSocialModel& Model = *Domain->GetModel();
	Expect(TEXT("SocialAllegianceState"), true, EAcUiStateKind::Unavailable, TEXT("nothing sent"));
	Expect(TEXT("SocialFellowshipState"), true, EAcUiStateKind::Unavailable, TEXT("nothing sent"));
	Expect(TEXT("SocialFriendsState"), true, EAcUiStateKind::Unavailable, TEXT("nothing sent"));
	Expect(TEXT("SocialSquelchState"), true, EAcUiStateKind::Unavailable, TEXT("nothing sent"));
	// Sent, and empty.
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, FString(), FAcAllegianceMemberValue(),
		FAcAllegianceMemberValue(), {});
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {});
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {});
	Expect(TEXT("SocialAllegianceState"), true, EAcUiStateKind::Empty, TEXT("empty"));
	Expect(TEXT("SocialFellowshipState"), false, EAcUiStateKind::Empty, TEXT("empty (retail's creation form instead)"));
	TestTrue(TEXT("not in a fellowship: the creation form"), Social->WidgetTree->FindWidget(TEXT("FellowshipCreateArea"))
		->IsVisible());
	Expect(TEXT("SocialFriendsState"), true, EAcUiStateKind::Empty, TEXT("empty"));
	Expect(TEXT("SocialSquelchState"), true, EAcUiStateKind::Empty, TEXT("empty"));
	TestFalse(TEXT("an empty list shows no column header"),
		Social->WidgetTree->FindWidget(TEXT("SocialFriendHeader"))->IsVisible() ||
		Social->WidgetTree->FindWidget(TEXT("SocialSquelchHeader"))->IsVisible());
	TestFalse(TEXT("nor does the allegiance show its rows"),
		Social->WidgetTree->FindWidget(TEXT("SocialPatronRow"))->IsVisible() ||
		Social->WidgetTree->FindWidget(TEXT("SocialMonarchRow"))->IsVisible());
	// With rows: no state blocks, the headers shown.
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000501, TEXT("Friend One"), true)});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(TEXT("Spammer"), false)});
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)});
	Expect(TEXT("SocialFriendsState"), false, EAcUiStateKind::Empty, TEXT("rows"));
	Expect(TEXT("SocialSquelchState"), false, EAcUiStateKind::Empty, TEXT("rows"));
	Expect(TEXT("SocialAllegianceState"), false, EAcUiStateKind::Empty, TEXT("sworn"));
	TestTrue(TEXT("a list with rows shows its column header"),
		Social->WidgetTree->FindWidget(TEXT("SocialFriendHeader"))->IsVisible() &&
		Social->WidgetTree->FindWidget(TEXT("SocialSquelchHeader"))->IsVisible());
	// Retail's single Patron and monarch row when the patron is the monarch.
	const UAcUiListRow* PatronHeader = Find<UAcUiListRow>(*Social, TEXT("SocialPatronHeader"));
	TestTrue(TEXT("sworn to the monarch: one Patron and monarch row"), PatronHeader != nullptr &&
		PatronHeader->IsVisible() && PatronHeader->GetCellText(0).ToString() == TEXT("Patron and monarch") &&
		!Social->WidgetTree->FindWidget(TEXT("SocialMonarchRow"))->IsVisible());
	return true;
}

// The frame's status line belongs to the tab shown: how full its list is (fellows, friends, squelches)
// on that tab alone, and an action's outcome on every tab while it lasts, in its tone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetFooterStatusTest,
	"Mattekar.UI.Social.FooterStatusPerTab",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetFooterStatusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = PopulatedDomain();
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	Social->SetActiveTabForVerification(0);
	TestEqual(TEXT("Allegiance: no line of its own"), StatusOf(*Social), FString());
	Social->SetActiveTabForVerification(1);
	TestEqual(TEXT("Fellowship: its members"), StatusOf(*Social), FString(TEXT("2 of 9 members")));
	Social->SetActiveTabForVerification(2);
	TestEqual(TEXT("Friends: its friends"), StatusOf(*Social), FString(TEXT("2 of 100 friends")));
	Social->SetActiveTabForVerification(3);
	TestEqual(TEXT("Squelch: its squelches"), StatusOf(*Social), FString(TEXT("1 of 100 squelched")));
	TestTrue(TEXT("in the muted tone"), Social->GetWindowFrame()->GetStatusTone() == EAcUiTone::Muted);
	const UAcUiTabStrip* Strip = Social->GetWindowFrame()->GetTabStrip();
	TestTrue(TEXT("the tabs count their lists"), Strip->GetTabItemCount(0) == -1 && Strip->GetTabItemCount(1) == 2 &&
		Strip->GetTabItemCount(2) == 2 && Strip->GetTabItemCount(3) == 1);

	// A family the game has not sent says so in its own list, never in another tab's line.
	FAcUiModelTestAccess::SetSocialUnavailable(*Domain->GetModel(), true, false, false, false);
	TestEqual(TEXT("the Squelch line is still its own"), StatusOf(*Social), FString(TEXT("1 of 100 squelched")));
	Social->SetActiveTabForVerification(1);
	TestEqual(TEXT("and the Fellowship tab has no count line"), StatusOf(*Social), FString());
	TestEqual(TEXT("nor a count on its tab"), Strip->GetTabItemCount(1), -1);

	// An action's outcome keeps its line and tone when a family goes missing meanwhile.
	UAcSocialModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetSocialOperation(Model, EAcSocialOperationStatus::Succeeded, TEXT("Done."));
	TestTrue(TEXT("an outcome on every tab, in its tone"), StatusOf(*Social) == TEXT("Done.") &&
		Social->GetWindowFrame()->GetStatusTone() == EAcUiTone::Positive);
	FAcUiModelTestAccess::SetSocialUnavailable(Model, false, false, true, false);
	TestTrue(TEXT("the friends going missing does not take the outcome's line or tone"),
		StatusOf(*Social) == TEXT("Done.") && Social->GetWindowFrame()->GetStatusTone() == EAcUiTone::Positive);
	// A connection warning ends when the game sends again, as a snapshot ends it.
	FAcUiModelTestAccess::SetSocialOperation(Model, EAcSocialOperationStatus::Unavailable,
		TEXT("Not connected to the game."));
	TestTrue(TEXT("a warning in its tone"), Social->GetWindowFrame()->GetStatusTone() == EAcUiTone::Warning);
	Social->SetActiveTabForVerification(3);
	FAcUiModelTestAccess::SetSocialUnavailable(Model, false, false, true, false);
	TestEqual(TEXT("the game sending again ends it: the tab's own line"), StatusOf(*Social),
		FString(TEXT("1 of 100 squelched")));
	return true;
}

// Social's rendered text is player text on every tab, in every state: no developer text, jargon or
// all-caps word (the text check's advisory rules asserted, ADR 0046 P3-11).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSocialWidgetTextCheckCleanTest,
	"Mattekar.UI.Social.TextCheckClean",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSocialWidgetTextCheckCleanTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the rendered text checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = PopulatedDomain();
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	const auto Check = [this, Social, &Viewport](const TCHAR* When)
	{
		for (int32 Tab = 0; Tab < 4; ++Tab)
		{
			Social->SetActiveTabForVerification(Tab);
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			}
			TArray<FAcUiTextRun> Runs;
			bool bTruncated = false;
			if (const TSharedPtr<SWidget> Slate = Social->GetCachedWidget())
			{
				AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
			}
			for (const FAcUiTextRun& Run : Runs)
			{
				for (const FAcUiTextFinding& Finding : Run.Findings)
				{
					AddError(FString::Printf(TEXT("%s, tab %d: '%s' %s (%s)"), When, Tab, *Run.Text,
						*Finding.Rule.ToString(), *Finding.Match));
				}
			}
		}
	};
	Check(TEXT("populated"));
	UAcSocialModel& Model = *Domain->GetModel();
	if (UAcUiButton* Break = Find<UAcUiButton>(*Social, TEXT("SocialBreak")))
	{
		Break->OnClicked.Broadcast();
	}
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("Test Order"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)}, TEXT("Eager Recruit"));
	Check(TEXT("a question and a request"));
	FAcUiModelTestAccess::SetSocialUnavailable(Model, true, true, true, true);
	Check(TEXT("not available"));
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {});
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, FString(), FAcAllegianceMemberValue(),
		FAcAllegianceMemberValue(), {});
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {});
	Check(TEXT("empty"));
	return true;
}

// #2495 (#2475's sweep): Social lays out on its first paint: each tab, a request arriving, a fellowship joined, a
// member chosen, and a list growing past its room and shrinking back (its scroll bar's room is kept).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiSettleSocialTest,
	"Mattekar.UI.Settle.Social",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiSettleSocialTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSocialWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcSocialDomain* Domain = FAcUiModelTestAccess::MakeSocialDomain();
	UAcSocialModel& Model = *Domain->GetModel();
	FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("The Order of the Long Winter Evenings"),
		Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")), Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
		{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310), Member(0x50000411, TEXT("Squire"),
			TEXT("Vassal Two"), 120)});
	FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {});
	FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, {Friend(0x50000301, TEXT("Ann"), true)});
	FAcUiModelTestAccess::SetSocialSquelches(Model, PlayerIid, {Squelch(TEXT("Loud Person"), false)});
	// Opened with no paint between: the first step's paint is the window's first.
	UAcSocialWidget* Social = OpenSocial(*this, Viewport, Domain);
	if (Social == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Social->RemoveFromParent(); };
	const auto ManyFriends = [](int32 Count)
	{
		TArray<FAcFriendValue> Friends;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Friends.Add(Friend(0x50000301 + Index, *FString::Printf(TEXT("Friend %d"), Index), Index % 2 == 0));
		}
		return Friends;
	};
	TArray<AcUiSettleTests::FStep> Steps;
	Steps.Add({TEXT("open on Allegiance"), []() {}});
	Steps.Add({TEXT("choose a vassal"), [&]() { Social->ActivateVassal(0x50000411); }});
	Steps.Add({TEXT("an allegiance request arrives"), [&]()
	{
		FAcUiModelTestAccess::SetSocialAllegiance(Model, PlayerIid, TEXT("The Order of the Long Winter Evenings"),
			Member(0x50000401, TEXT("Lord"), TEXT("Test Monarch")),
			Member(0x50000402, TEXT("Baron"), TEXT("Test Patron")),
			{Member(0x50000410, TEXT("Squire"), TEXT("Vassal One"), 310)}, TEXT("Eager Recruit"));
	}});
	Steps.Add({TEXT("the Fellowship tab, in none"), [&]() { Social->SetActiveTabForVerification(1); }});
	Steps.Add({TEXT("a fellowship invitation arrives"), [&]()
	{
		FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, 0u, FString(), {}, TEXT("Generous Leader"));
	}});
	Steps.Add({TEXT("a fellowship joined"), [&]()
	{
		FAcUiModelTestAccess::SetSocialFellowship(Model, PlayerIid, PlayerIid, TEXT("Hunting Party"),
			{Fellow(PlayerIid, TEXT("Test Player"), 50, 100, true), Fellow(0x50000201, TEXT("Generous Leader"), 80, 100),
				Fellow(0x50000202, TEXT("Third Fellow Of The Long Winter Evenings"), 10, 100)});
	}});
	Steps.Add({TEXT("choose a fellow"), [&]() { Social->ActivateFellow(0x50000202); }});
	// A question in place of the controls, and the controls back (the kit's confirmation asks its panel to settle).
	Steps.Add({TEXT("Dismiss asks first"), [&]()
	{
		if (UAcUiButton* Dismiss = Find<UAcUiButton>(*Social, TEXT("SocialDismiss")))
		{
			Dismiss->OnClicked.Broadcast();
		}
		const UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Social, TEXT("SocialFellowshipPrompt"));
		TestTrue(TEXT("the question is asked"), Prompt != nullptr && Prompt->IsPending());
	}});
	Steps.Add({TEXT("its cancel relabelled while it asks"), [&]()
	{
		if (UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Social, TEXT("SocialFellowshipPrompt")))
		{
			Prompt->SetCancelLabel(FText::FromString(TEXT("Keep them in the fellowship")));
		}
	}});
	Steps.Add({TEXT("the question answered no"), [&]()
	{
		if (UAcUiConfirmation* Prompt = Find<UAcUiConfirmation>(*Social, TEXT("SocialFellowshipPrompt")))
		{
			Prompt->Dismiss();
		}
	}});
	Steps.Add({TEXT("the Friends tab"), [&]() { Social->SetActiveTabForVerification(2); }});
	Steps.Add({TEXT("the friends grow past the list"), [&]()
	{
		FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, ManyFriends(30));
	}});
	Steps.Add({TEXT("choose a friend"), [&]() { Social->ActivateFriend(0x50000303); }});
	Steps.Add({TEXT("the friends fit again"), [&]()
	{
		FAcUiModelTestAccess::SetSocialFriends(Model, PlayerIid, ManyFriends(2));
	}});
	Steps.Add({TEXT("the Squelch tab"), [&]() { Social->SetActiveTabForVerification(3); }});
	Steps.Add({TEXT("choose a squelch"), [&]() { Social->ActivateSquelch(TEXT("Loud Person")); }});
	Steps.Add({TEXT("not available"), [&]()
	{
		FAcUiModelTestAccess::SetSocialUnavailable(Model, true, true, true, true);
	}});
	Steps.Add({TEXT("back to Allegiance"), [&]() { Social->SetActiveTabForVerification(0); }});
	AcUiSettleTests::CheckSteps(*this, *Social, [&]()
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	}, Steps);
	return true;
}

#endif
