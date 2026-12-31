#include "AcFindTargetWidget.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcFindTargetDomain.h"
#include "AcHudLayoutTestViewport.h"
#include "AcTextStyle.h"
#include "AcUiKitConformance.h"
#include "AcUiPresentation.h"
#include "AcUiTextCheck.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSlider.h"
#include "Kit/AcUiWindowFrame.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "UObject/UObjectIterator.h"
#include "MattekarPlayerSettings.h"

#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace AcFindTargetWidgetTests
{
	/** Find Target on, its domain presenting through a test window manager on a painted viewport. */
	struct FFixture
	{
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcFindTargetDomain* Domain = NewObject<UAcFindTargetDomain>();
		bool bWasEnabled = false;

		FFixture()
		{
			UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
			bWasEnabled = Settings->GetEnableFindTarget();
			Settings->SetEnableFindTarget(true);
			Domain->BindForTesting(Viewport.World, Manager);
		}

		~FFixture()
		{
			Domain->OnBridgeLost();
			UMattekarPlayerSettings::Get()->SetEnableFindTarget(bWasEnabled);
		}

		UAcFindTargetWidget* Open()
		{
			Domain->OpenWindow();
			Paint();
			return Domain->IsWindowOpen() ? FindWindow() : nullptr;
		}

		UAcFindTargetWidget* FindWindow() const
		{
			for (TObjectIterator<UAcFindTargetWidget> It; It; ++It)
			{
				if (It->GetWorld() == Viewport.World && It->IsWindowOpen())
				{
					return *It;
				}
			}
			return nullptr;
		}

		void Paint() const
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		void Look(double Now) const
		{
			TArray<AcFindTarget::FCandidate> Candidates;
			const auto Add = [&Candidates](int64 Iid, const TCHAR* Name, double Meters)
			{
				AcFindTarget::FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
				Candidate.ObjectIid = Iid;
				Candidate.Name = Name;
				Candidate.Relative = FVector(Meters, 0.0, 0.0);
			};
			Add(0x50000001, TEXT("Mosswart Elder"), 61.0);
			Add(0x50000002, TEXT("Mosswart"), 38.4);
			Add(0x50000003, TEXT("Drudge"), 12.0);
			Domain->LookForTesting(Now, Candidates);
		}

		void BuildNearby(double Now) const
		{
			TArray<AcFindTarget::FNearbyObject> Objects;
			const auto Add = [&Objects](int64 Iid, const TCHAR* Name, double Meters, uint32 ItemType,
				uint32 DescriptionFlags, bool bAttackable)
			{
				AcFindTarget::FNearbyObject& Object = Objects.AddDefaulted_GetRef();
				Object.ObjectIid = Iid;
				Object.Name = Name;
				Object.Relative = FVector(0.0, Meters, 0.0);
				Object.DistanceMeters = Meters;
				Object.ItemType = ItemType;
				Object.DescriptionFlags = DescriptionFlags;
				Object.bAttackable = bAttackable;
			};
			Add(0x70000001, TEXT("Portal to Holtburg"), 30.0, 0x10000000, 0, false);
			Add(0x70000002, TEXT("Portal to Arwic"), 45.0, 0x10000000, 0, false);
			Add(0x70000003, TEXT("Door"), 12.0, 0x80, 0x1000, false);
			Add(0x70000004, TEXT("Drudge Skulker"), 20.0, 0x10, 0x10, true);
			Add(0x70000005, TEXT("Town Crier"), 8.0, 0x10, 0, false);
			Domain->BuildNearbyForTesting(Now, Objects);
		}
	};
}

// find_target.md: the window opens on Nearby, lists the targets nearest first with their distance, edits the watch
// list (a row's box turns a name off, Remove takes the selected row), sets the options, and closes by its hook; with
// Enable Find Target off it does not open and the watch stops.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetWindowTest,
	"Mattekar.UI.FindTarget.Window",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFindTargetWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FFixture Fixture;
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window opens"), Window))
	{
		return false;
	}
	TestEqual(TEXT("on Nearby"), Window->GetActiveTab(), static_cast<int32>(UAcFindTargetWidget::NearbyTab));
	Window->ShowTab(UAcFindTargetWidget::DetectedTab);
	TestEqual(TEXT("nothing detected yet"), Window->GetShownDetectedRows(), 0);

	TestEqual(TEXT("a name is added"), Fixture.Domain->AddWatchName(TEXT("mosswart"), false), AcFindTarget::EAddResult::Added);
	Fixture.Look(0.0);
	FString Alert;
	TestTrue(TEXT("a chat line waits"), Fixture.Domain->PopAlertForTesting(0.0, Alert));
	TestEqual(TEXT("naming both, nearest first"), Alert,
		FString(TEXT("Target Detected: Mosswart (38 m), Mosswart Elder (61 m)")));
	Window->Refresh();
	TestEqual(TEXT("two rows"), Window->GetShownDetectedRows(), 2);
	if (UAcUiListRow* First = Window->GetDetectedRow(0))
	{
		TestEqual(TEXT("the nearest first"), First->GetCellText(0).ToString(), FString(TEXT("Mosswart")));
		TestEqual(TEXT("its distance"), First->GetCellText(1).ToString(), FString(TEXT("38 m")));
	}

	Window->ShowTab(UAcFindTargetWidget::WatchListTab);
	TestEqual(TEXT("one watched name"), Window->GetShownWatchRows(), 1);
	TestFalse(TEXT("Add name waits for a name"), Window->GetAddNameButton()->GetIsEnabled());
	TestFalse(TEXT("Remove waits for a selection"), Window->GetRemoveButton()->GetIsEnabled());
	TestFalse(TEXT("nothing is selected in the world"), Window->GetAddSelectedButton()->GetIsEnabled());
	UAcUiCheckBox* RowCheck = Window->GetWatchRowCheck(0);
	UAcUiListRow* WatchRow = Window->GetWatchRow(0);
	if (!TestTrue(TEXT("the row's controls"), RowCheck && WatchRow))
	{
		return false;
	}
	FAcUiPayload RowPayload = WatchRow->GetPayload();
	RowCheck->OnPayloadCheckChanged().Broadcast(*RowCheck, false, RowPayload);
	TestFalse(TEXT("its box turns the name off"), Fixture.Domain->GetWatchList()[0].bEnabled);
	Window->Refresh();
	TestTrue(TEXT("drawn dimmed"), Window->GetWatchRow(0)->IsUnavailable());
	Fixture.Look(1.0);
	TestEqual(TEXT("an off name detects nothing"), Fixture.Domain->GetDetected().Num(), 0);

	WatchRow->OnPayloadClicked().Broadcast(*WatchRow, RowPayload);
	TestEqual(TEXT("a click selects the row"), Window->GetSelectedWatchIndex(), 0);
	TestTrue(TEXT("Remove is available"), Window->GetRemoveButton()->GetIsEnabled());
	UAcUiButton* Remove = Window->GetRemoveButton();
	Remove->OnPayloadClicked().Broadcast(*Remove, FAcUiPayload());
	TestEqual(TEXT("Remove takes it"), Fixture.Domain->GetWatchList().Num(), 0);
	TestEqual(TEXT("and its row"), Window->GetShownWatchRows(), 0);

	AcFindTarget::FOptions Options = Fixture.Domain->GetOptions();
	Options.DetectionRange = 37;
	Fixture.Domain->SetOptions(Options);
	TestEqual(TEXT("the range steps by 5"), Fixture.Domain->GetOptions().DetectionRange, 35);

	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("the close hook closes it (the frame's close, Escape)"),
		Fixture.Manager->RunWindowHook(TEXT("FindTarget"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome) &&
		!Fixture.Domain->IsWindowOpen());
	// A tab is honoured by CallShowTab (the menu's tab entries); CallOpen opens on the window's own tab.
	TestTrue(TEXT("the open hook opens it on a tab"),
		Fixture.Manager->RunWindowHook(TEXT("FindTarget"), EAcUiControlDecision::CallShowTab,
			UAcFindTargetWidget::OptionsTab, Outcome) && Window->GetActiveTab() == UAcFindTargetWidget::OptionsTab);

	UMattekarPlayerSettings::Get()->SetEnableFindTarget(false);
	Fixture.Domain->CloseWindow();
	TestFalse(TEXT("off, it does not open"), Fixture.Domain->OpenWindow());
	return true;
}

// find_target.md "Nearby": the kind boxes (only Other at first), the groups (a group's arrow opens it), the order, and the
// list dropped when the window closes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetNearbyWindowTest,
	"Mattekar.UI.FindTarget.Nearby.Window",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetNearbyWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFindTargetWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FFixture Fixture;
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window opens"), Window))
	{
		return false;
	}
	TestEqual(TEXT("nothing listed before the first build"), Window->GetShownNearbyRows(), 0);
	AcFindTarget::FOptions Options = Fixture.Domain->GetOptions();
	Options.NearbyOrder = AcFindTarget::ENearbyOrder::Distance;
	Fixture.Domain->SetOptions(Options);
	Fixture.BuildNearby(0.0);
	Window->Refresh();
	const auto Label = [Window](int32 Index)
	{
		const UAcUiListRow* Row = Window->GetNearbyRow(Index);
		return Row ? Row->GetCellText(1).ToString() : FString();
	};
	// Only Other at first: the NPC, the door and the two portals as one group; the drudge is a monster.
	if (!TestEqual(TEXT("three rows"), Window->GetShownNearbyRows(), 3))
	{
		return false;
	}
	TestEqual(TEXT("the NPC first"), Label(0), FString(TEXT("Town Crier")));
	TestEqual(TEXT("then the door"), Label(1), FString(TEXT("Door")));
	TestEqual(TEXT("then the portals' group"), Label(2), FString(TEXT("Portals (2)")));
	TestEqual(TEXT("a group shows its nearest member's distance"),
		Window->GetNearbyRow(2)->GetCellText(2).ToString(), FString(TEXT("30 m")));
	TestFalse(TEXT("a plain row has no arrow"),
		Window->GetNearbyToggle(0)->GetVisibility() == ESlateVisibility::Visible);
	UAcUiButton* Arrow = Window->GetNearbyToggle(2);
	TestTrue(TEXT("a group row has its arrow"), Arrow->GetVisibility() == ESlateVisibility::Visible);
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	ON_SCOPE_EXIT { AcUiTheme::Apply(SavedTheme); };
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	Fixture.Paint();
	if (const UImage* Triangle = Arrow->GetLabelImage())
	{
		const FVector2D Size = Triangle->GetCachedGeometry().GetLocalSize();
		TestTrue(TEXT("the icon padding leaves the full triangle"), Size.Equals(FVector2D(10.0, 7.0), 0.01));
		TestEqual(TEXT("the closed triangle points right"), Triangle->GetRenderTransformAngle(), -90.0f);
	}
	else
	{
		AddError(TEXT("switching to ACUI should give the group a triangle"));
	}
	Arrow->OnPayloadClicked().Broadcast(*Arrow, Arrow->GetPayload());
	if (const UImage* Triangle = Arrow->GetLabelImage())
	{
		TestEqual(TEXT("the open triangle points down"), Triangle->GetRenderTransformAngle(), 0.0f);
	}
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar));
	TestNull(TEXT("leaving ACUI restores the text glyph"), Arrow->GetLabelImage());
	TestEqual(TEXT("its arrow opens it: the members follow"), Window->GetShownNearbyRows(), 5);
	TestEqual(TEXT("the nearer portal first"), Label(3), FString(TEXT("Portal to Holtburg")));
	Fixture.BuildNearby(1.0);
	Window->Refresh();
	TestEqual(TEXT("it stays open across builds"), Window->GetShownNearbyRows(), 5);

	UAcUiCheckBox* Monsters = Window->GetShowMonstersCheck();
	Monsters->OnPayloadCheckChanged().Broadcast(*Monsters, true, Monsters->GetPayload());
	TestTrue(TEXT("the Monsters box is saved with the options"), Fixture.Domain->GetOptions().bShowMonsters);
	Window->Refresh();
	TestEqual(TEXT("and lists the drudge"), Window->GetShownNearbyRows(), 6);
	UAcUiCheckBox* ExpandAll = Window->GetExpandAllCheck();
	ExpandAll->OnPayloadCheckChanged().Broadcast(*ExpandAll, true, ExpandAll->GetPayload());
	Window->Refresh();
	TestEqual(TEXT("Expand All: a row per object, no groups"), Window->GetShownNearbyRows(), 5);

	Fixture.Domain->CloseWindow();
	TestFalse(TEXT("closed, the list is dropped"), Fixture.Domain->HasNearby());
	Window = Fixture.Open();
	TestTrue(TEXT("and it opens on Nearby again"), Window && Window->GetActiveTab() == UAcFindTargetWidget::NearbyTab);
	return true;
}

// standards/windows/find_target.md "Options": Mark Targets in the World and Sound Alert start off, the default chime
// shows by name with Use Default unavailable, Alert Volume starts at 70% and steps by 5, and a refused sound file says
// why in the footer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetOptionsWindowTest,
	"Mattekar.UI.FindTarget.Options.Window",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetOptionsWindowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFindTargetWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FFixture Fixture;
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	Window->ShowTab(UAcFindTargetWidget::OptionsTab);
	Window->Refresh();
	UAcUiCheckBox* Mark = Window->GetMarkCheck();
	UAcUiCheckBox* Sound = Window->GetSoundAlertCheck();
	if (!TestTrue(TEXT("the options' controls"), Mark && Sound && Window->GetVolumeSlider() &&
		Window->GetSoundNameText() && Window->GetUseDefaultButton() && Window->GetChooseSoundButton()))
	{
		return false;
	}
	TestFalse(TEXT("Mark Targets in the World starts off"), Mark->IsChecked());
	TestFalse(TEXT("Sound Alert starts off"), Sound->IsChecked());
	TestEqual(TEXT("the default chime by name"), Window->GetSoundNameText()->GetText().ToString(),
		FString(TEXT("Default Chime")));
	TestFalse(TEXT("Use Default is unavailable while it is in use"), Window->GetUseDefaultButton()->GetIsEnabled());
	TestTrue(TEXT("Choose Sound is available"), Window->GetChooseSoundButton()->GetIsEnabled());
	TestEqual(TEXT("Alert Volume starts at 70%"), Window->GetVolumeSlider()->GetValue(), 70.0f);

	FAcUiPayload MarkPayload = Mark->GetPayload();
	Mark->OnPayloadCheckChanged().Broadcast(*Mark, true, MarkPayload);
	FAcUiPayload SoundPayload = Sound->GetPayload();
	Sound->OnPayloadCheckChanged().Broadcast(*Sound, true, SoundPayload);
	TestTrue(TEXT("both boxes act at once"), Fixture.Domain->GetOptions().bMarkInWorld &&
		Fixture.Domain->GetOptions().bSoundAlert);
	Window->GetVolumeSlider()->OnValueChanged.Broadcast(42.0f);
	TestEqual(TEXT("the volume steps by 5"), Fixture.Domain->GetOptions().AlertVolume, 40);

	const FString Missing = FPaths::Combine(AcTestScratch::Dir(), TEXT("no-such-alert.wav"));
	TestFalse(TEXT("a file that cannot be read is refused"), Fixture.Domain->UseSoundFile(Missing));
	Window->Refresh();
	TestFalse(TEXT("and the footer says why"), Window->GetWindowChrome()->GetStatus().IsEmpty());
	TestEqual(TEXT("the sound is unchanged"), Window->GetSoundNameText()->GetText().ToString(),
		FString(TEXT("Default Chime")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetContrastTest,
	"Mattekar.UI.FindTarget.Options.Contrast",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetContrastTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the contrast switch checks are skipped"));
		return true;
	}
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<bool> SavedContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetHighContrastOverride(SavedContrast);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiPresentation::SetHighContrastOverride(false);
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	AcFindTargetWidgetTests::FFixture Fixture;
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	Window->ShowTab(UAcFindTargetWidget::OptionsTab);
	AcUiPresentation::SetHighContrastOverride(true);
	AcUiPresentation::SetHighContrastOverride(false);
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Mattekar));
	for (const TCHAR* Name : {TEXT("FindTargetRangeLabel"), TEXT("FindTargetRangeValue"),
		TEXT("FindTargetVolumeLabel"), TEXT("FindTargetVolumeValue")})
	{
		const UTextBlock* Block = Cast<UTextBlock>(Window->GetWidgetFromName(FName(Name)));
		if (TestNotNull(Name, Block))
		{
			TestEqual(Name, Block->GetColorAndOpacity().GetSpecifiedColor(), AcTextStyle::Text());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetLargeTextTest,
	"Mattekar.UI.FindTarget.LargeText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetLargeTextTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the large text checks are skipped"));
		return true;
	}
	const TSharedRef<const FAcUiResolvedTheme> SavedTheme = AcUiTheme::GetShared();
	const TOptional<float> SavedScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetTextScaleOverride(SavedScale);
		AcUiTheme::Apply(SavedTheme);
	};
	AcUiPresentation::SetTextScaleOverride(1.5f);
	AcUiTheme::Apply(AcUiTheme::LoadFromDisk(EAcUiStyle::Acui));
	AcFindTargetWidgetTests::FFixture Fixture;
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	const UWidget* Pages = Window->GetWidgetFromName(TEXT("FindTargetPages"));
	UScrollBox* Options = Cast<UScrollBox>(Window->GetWidgetFromName(TEXT("FindTargetOptionsScroll")));
	if (!TestNotNull(TEXT("the page area"), Pages) || !TestNotNull(TEXT("scrollable options"), Options))
	{
		return false;
	}
	const auto Fits = [Pages](const UWidget& Control)
	{
		const FGeometry& Area = Pages->GetCachedGeometry();
		const FGeometry& Box = Control.GetCachedGeometry();
		const FVector2D Offset = Area.AbsoluteToLocal(Box.GetAbsolutePosition());
		const FVector2D Size = Box.GetLocalSize();
		return Size.X > 0.0 && Size.Y > 0.0 && Size.X + 1.0 >= Control.GetDesiredSize().X &&
			Offset.X >= -1.0 && Offset.Y >= -1.0 && Offset.X + Size.X <= Area.GetLocalSize().X + 1.0 &&
			Offset.Y + Size.Y <= Area.GetLocalSize().Y + 1.0;
	};
	Fixture.Paint();
	TestTrue(TEXT("the selected sort fits"), Fits(*Window->GetNearbyOrder()));
	TestTrue(TEXT("Other fits"), Fits(*Window->GetShowOtherCheck()));
	Window->ShowTab(UAcFindTargetWidget::WatchListTab);
	Fixture.Paint();
	Fixture.Paint();
	TestTrue(TEXT("Remove fits"), Fits(*Window->GetRemoveButton()));
	Window->ShowTab(UAcFindTargetWidget::OptionsTab);
	Fixture.Paint();
	Fixture.Paint();
	Options->ScrollToEnd();
	Fixture.Paint();
	TestTrue(TEXT("the sound controls fit"), Fits(*Window->GetChooseSoundButton()) && Fits(*Window->GetTestSoundButton()));
	TestTrue(TEXT("Alert Volume is reachable"), Fits(*Window->GetVolumeSlider()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConformanceFindTargetTest,
	"Mattekar.UI.Kit.Conformance.FindTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConformanceFindTargetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcFindTargetWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the window checks are skipped"));
		return true;
	}
	FFixture Fixture;
	Fixture.Domain->AddWatchName(TEXT("Mosswart"), true);
	UAcFindTargetWidget* Window = Fixture.Open();
	if (!TestNotNull(TEXT("the window"), Window))
	{
		return false;
	}
	Fixture.Look(0.0);
	Fixture.BuildNearby(0.0);
	for (const int32 Tab : {0, 1, 2, 3})
	{
		Window->ShowTab(Tab);
		Fixture.Paint();
		TArray<AcUiKitConformance::FFinding> Findings;
		AcUiKitConformance::Check(*Window, Findings);
		for (const AcUiKitConformance::FFinding& Finding : Findings)
		{
			AddError(FString::Printf(TEXT("tab %d: %s: %s"), Tab, *Finding.Widget, *Finding.Rule.ToString()));
		}
		TArray<FAcUiTextRun> Runs;
		bool bTruncated = false;
		if (const TSharedPtr<SWidget> Slate = Window->GetCachedWidget())
		{
			AcUiTextCheck::CollectSlateRuns(*Slate, FVector2D::ZeroVector, Runs, bTruncated);
		}
		for (const FAcUiTextRun& Run : Runs)
		{
			for (const FAcUiTextFinding& Finding : Run.Findings)
			{
				AddError(FString::Printf(TEXT("tab %d: '%s' is flagged %s ('%s')"), Tab, *Run.Text,
					*Finding.Rule.ToString(), *Finding.Match));
			}
		}
		TestTrue(FString::Printf(TEXT("tab %d has text"), Tab), Runs.Num() > 3);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcFindTargetStoreTest,
	"Mattekar.UI.FindTarget.Store",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcFindTargetStoreTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::Combine(AcTestScratch::Dir(), TEXT("FindTargetStore"),
		FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FString Path = FPaths::Combine(Directory, TEXT("00000001.json"));

	UAcFindTargetDomain* Writer = NewObject<UAcFindTargetDomain>();
	Writer->UseStoreForTesting(1, Path);
	TestEqual(TEXT("a character with no file starts with an empty list"), Writer->GetWatchList().Num(), 0);
	Writer->AddWatchName(TEXT("Drudge"), false);
	Writer->AddWatchName(TEXT("Banderling Scout"), true);
	Writer->SetWatchNameEnabled(0, false);
	AcFindTarget::FOptions Options;
	Options.DetectionRange = 100;
	Options.bChatAlert = false;
	Writer->SetOptions(Options);
	TestTrue(TEXT("a change writes the character's list"), FPaths::FileExists(Path));

	UAcFindTargetDomain* Reader = NewObject<UAcFindTargetDomain>();
	Reader->UseStoreForTesting(1, Path);
	const TConstArrayView<AcFindTarget::FWatchName> List = Reader->GetWatchList();
	if (TestEqual(TEXT("the list reads back whole"), List.Num(), 2))
	{
		TestTrue(TEXT("names, kinds and off states come back in order"),
			List[0] == AcFindTarget::FWatchName{TEXT("Drudge"), false, false} &&
			List[1] == AcFindTarget::FWatchName{TEXT("Banderling Scout"), true, true});
	}
	TestTrue(TEXT("the options come back"), Reader->GetOptions() == Options);

	Reader->UseStoreForTesting(2, FPaths::Combine(Directory, TEXT("00000002.json")));
	TestEqual(TEXT("another character starts empty"), Reader->GetWatchList().Num(), 0);

	const FString Broken = FPaths::Combine(Directory, TEXT("00000003.json"));
	FFileHelper::SaveStringToFile(TEXT("{ not json"), *Broken);
	AddExpectedMessage(TEXT("is not a watch list"), EAutomationExpectedMessageFlags::Contains, 3);
	Reader->UseStoreForTesting(3, Broken);
	TestEqual(TEXT("a file that is not a watch list starts empty"), Reader->GetWatchList().Num(), 0);
	TestTrue(TEXT("and with the default options"), Reader->GetOptions() == AcFindTarget::FOptions());
	TestTrue(TEXT("the unreadable file is set aside, not lost"), FPaths::FileExists(Broken + TEXT(".unreadable")));
	Reader->AddWatchName(TEXT("Mosswart"), false);
	FString Kept;
	FFileHelper::LoadFileToString(Kept, *(Broken + TEXT(".unreadable")));
	TestEqual(TEXT("a save after it leaves the set-aside file alone"), Kept, FString(TEXT("{ not json")));
	FFileHelper::SaveStringToFile(TEXT("{ broken again"), *Broken);
	Reader->UseStoreForTesting(3, Broken);
	FString KeptFirst;
	FString KeptSecond;
	FFileHelper::LoadFileToString(KeptFirst, *(Broken + TEXT(".unreadable")));
	FFileHelper::LoadFileToString(KeptSecond, *(Broken + TEXT(".unreadable.1")));
	TestTrue(TEXT("a second unreadable file is set aside beside the first, not over it"),
		KeptFirst == TEXT("{ not json") && KeptSecond == TEXT("{ broken again"));

	const FString Newer = FPaths::Combine(Directory, TEXT("00000005.json"));
	const FString NewerText = TEXT("{\"version\":2,\"options\":{\"range\":50},\"names\":[{\"text\":\"Drudge\"}]}");
	FFileHelper::SaveStringToFile(NewerText, *Newer);
	Reader->UseStoreForTesting(5, Newer);
	TestEqual(TEXT("a newer version's list is not read as this one"), Reader->GetWatchList().Num(), 0);
	Reader->AddWatchName(TEXT("Mosswart"), false);
	FString NewerKept;
	FFileHelper::LoadFileToString(NewerKept, *(Newer + TEXT(".unreadable")));
	TestEqual(TEXT("and is kept, never overwritten"), NewerKept, NewerText);

	Reader->UseStoreForTesting(4, FString());
	Reader->AddWatchName(TEXT("Mosswart"), false);
	TestEqual(TEXT("with nowhere to save, the list still works"), Reader->GetWatchList().Num(), 1);
	return true;
}

#endif
