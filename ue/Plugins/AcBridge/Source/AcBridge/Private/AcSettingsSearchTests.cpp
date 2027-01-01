#include "AcSettingsWidget.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInputActionCatalog.h"
#include "AcSettingsModel.h"
#include "AcSettingsSearch.h"
#include "AcUiModTestActions.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiStateBlock.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/GameInstance.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// #9542: Settings' search.

namespace AcSettingsSearchTests
{
	using FAccess = FAcSettingsWidgetTestAccess;

	/** Settings on a page in a painted window, with a model of its own and writable bindings. */
	struct FShell
	{
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Widget = nullptr;
		UMattekarSettingsSubsystem* Settings = nullptr;
		UAcSettingsModel* Model = nullptr;
		TUniquePtr<AcUiPointerTests::FUiPointerTestWindow> Window;

		FShell(FAutomationTestBase& Test, FName Category, FIntPoint Size = FIntPoint(1920, 1080))
		{
			Test.AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error,
				EAutomationExpectedMessageFlags::Contains, -1, false);
			Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			FAccess::Initialize(*Widget);
			Settings = NewObject<UMattekarSettingsSubsystem>(NewObject<UGameInstance>());
			Model = NewObject<UAcSettingsModel>(Settings);
			Model->SetCommitted(FMattekarLocalSettingsValues{});
			FAcInputBindingSet Defaults;
			Defaults.ResetToDefaults();
			Model->SetBindingsCommitted(Defaults);
			FAccess::SetSubsystemModel(*Settings, Model);
			FAccess::SetBindingsWritable(*Settings);
			Widget->SetSettingsSubsystem(Settings);
			Widget->ShowSettings(false, Category);
			Widget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			Widget->AddToViewport(AcUiZBands::SystemMenu);
			if (FApp::CanEverRender())
			{
				Window = MakeUnique<AcUiPointerTests::FUiPointerTestWindow>(Viewport.Layer, Size);
			}
			Paint();
		}

		~FShell()
		{
			FAccess::SetSubsystemModel(*Settings, nullptr);
			Widget->SetSettingsSubsystem(nullptr);
			Widget->RemoveFromParent();
		}

		void Paint() const
		{
			for (int32 Frame = 0; Frame < 3 && Window.IsValid(); ++Frame)
			{
				Window->Paint();
			}
		}

		TArray<FString> Search(const TCHAR* Text) const
		{
			FAccess::Search(*Widget, Text);
			Paint();
			return FAccess::ShownRows(*Widget);
		}
	};

	static FAcSettingsSearchText MakeText(const TCHAR* Name, const TCHAR* Words, const TCHAR* Place, const TCHAR* Description)
	{
		FAcSettingsSearchText Text;
		Text.Name = FAcSettingsSearchText::Normalize(Name);
		Text.Words = FAcSettingsSearchText::Normalize(Words);
		Text.Place = FAcSettingsSearchText::Normalize(Place);
		Text.Description = FAcSettingsSearchText::Normalize(Description);
		Text.Keys = Words;
		return Text;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchMatchTest, "Mattekar.UI.Settings.Search.Matches",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchMatchTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	using ERank = EAcSettingsSearchRank;
	const FAcSettingsSearchText Limit = MakeText(TEXT("Frame Rate Limit"), TEXT("fps ["), TEXT("Graphics"),
		TEXT("Match your display's refresh rate."));
	const auto Rank = [&Limit](const TCHAR* Typed) { return FAcSettingsSearchQuery(Typed).Match(Limit); };
	TestEqual(TEXT("the start of a name's word"), Rank(TEXT("fra")), ERank::Name);
	TestEqual(TEXT("in any order, any case"), Rank(TEXT("LIMIT frame")), ERank::Name);
	TestEqual(TEXT("its whole name"), Rank(TEXT("frame rate limit")), ERank::WholeName);
	TestEqual(TEXT("without its spaces"), Rank(TEXT("framerate")), ERank::Name);
	TestEqual(TEXT("another word for it"), Rank(TEXT("fps")), ERank::Words);
	TestEqual(TEXT("its place"), Rank(TEXT("graphics limit")), ERank::Place);
	TestEqual(TEXT("its description, an apostrophe left out"), Rank(TEXT("displays")), ERank::Description);
	TestEqual(TEXT("a plural of its word"), Rank(TEXT("limits")), ERank::Name);
	TestEqual(TEXT("a sign it is bound to"), Rank(TEXT("[")), ERank::Words);
	TestEqual(TEXT("every word must match"), Rank(TEXT("frame shadows")), ERank::None);
	TestEqual(TEXT("not inside a description's word"), Rank(TEXT("fresh")), ERank::None);
	TestEqual(TEXT("a question's own words are left out"), Rank(TEXT("how do I set my frame limit")), ERank::None);
	TestEqual(TEXT("and are no hindrance"), Rank(TEXT("where is the frame limit")), ERank::Name);
	TestEqual(TEXT("alone they are words"), FAcSettingsSearchQuery(TEXT("do")).Match(
		MakeText(TEXT("Depth of Field"), TEXT("dof"), TEXT(""), TEXT(""))), ERank::Words);
	TestTrue(TEXT("spaces are no query"), FAcSettingsSearchQuery(TEXT("  ")).IsEmpty());
	TestEqual(TEXT("a British spelling"), FAcSettingsSearchQuery(TEXT("colour")).Match(
		MakeText(TEXT("Background Color"), TEXT(""), TEXT(""), TEXT(""))), ERank::Name);
	const auto Marked = [](const TCHAR* Typed, const TCHAR* Shown)
	{
		return FString::JoinBy(FAcSettingsSearchQuery(Typed).FindMarks(Shown), TEXT("|"),
			[Shown](const FTextRange& Range) { return FString(Shown).Mid(Range.BeginIndex, Range.Len()); });
	};
	TestEqual(TEXT("a letter only ending a word is not marked"), Marked(TEXT("a"), TEXT("Camera")), FString());
	TestEqual(TEXT("the phrase is marked in one piece"), Marked(TEXT("frame rate"), TEXT("Frame Rate Limit")), FString(TEXT("Frame Rate")));
	TestEqual(TEXT("every word there is marked, in any order"), Marked(TEXT("inventory loot"), TEXT("Open Inventory When Looting")),
		FString(TEXT("Inventory|Loot")));
	TestEqual(TEXT("each time it is there, a missing one passed over"), Marked(TEXT("limits shadows rate"),
		TEXT("Rate limit, limit rate")), FString(TEXT("Rate limit|limit rate")));
	TestEqual(TEXT("a word ending the text"), Marked(TEXT("a loot"), TEXT("Loot, then loot")), FString(TEXT("Loot|loot")));
	TestEqual(TEXT("a word in another's mark is no second mark"), Marked(TEXT("loot looting"), TEXT("Looting")), FString(TEXT("Looting")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchEveryRowTest, "Mattekar.UI.Settings.Search.FindsEveryRow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchEveryRowTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	Shell.Search(TEXT("a"));
	const TArray<FAcSettingsSearchPage>& Pages = FAccess::SearchIndex(*Shell.Widget).Pages;
	TestTrue(TEXT("every page was read"), Pages.Num() >= 7);
	for (int32 PageIndex = 0; PageIndex < Pages.Num(); ++PageIndex)
	{
		const FAcSettingsSearchPage& Page = Pages[PageIndex];
		TestEqual(FString::Printf(TEXT("%s: every row with a control has a name"), *Page.Category.ToString()),
			FString::Join(Page.UnnamedRows, TEXT(", ")), FString());
		TSet<int32> Covered;
		for (int32 OptionIndex = 0; OptionIndex < Page.Options.Num(); ++OptionIndex)
		{
			const FAcSettingsSearchOption& Option = Page.Options[OptionIndex];
			for (int32 Row = 0; Row < Option.RowCount; ++Row)
			{
				Covered.Add(Option.FirstRow + Row);
			}
			const TArray<FAcSettingsFoundPage> Found = FindSettings(FAcSettingsSearchQuery(Option.Name.ToString()), Pages).Pages;
			const bool bFound = Found.ContainsByPredicate([PageIndex, OptionIndex](const FAcSettingsFoundPage& FoundPage)
			{
				return FoundPage.Page == PageIndex && FoundPage.Sections.ContainsByPredicate(
					[OptionIndex](const FAcSettingsFoundSection& Section) { return Section.Options.Contains(OptionIndex); });
			});
			if (!bFound)
			{
				AddError(FString::Printf(TEXT("%s: '%s' is not found by its name"), *Page.Category.ToString(), *Option.Name.ToString()));
			}
		}
		const UVerticalBox* const Rows = FAccess::PageRows(*Shell.Widget, Page.Category);
		for (int32 Row = 0; Row < Rows->GetChildrenCount(); ++Row)
		{
			bool bHasControl = false;
			UWidgetTree::ForWidgetAndChildren(Rows->GetChildAt(Row), [&bHasControl](UWidget* Part)
			{
				bHasControl |= Part && Part->Implements<UAcUiKitChrome>();
				bHasControl |= Part && (Part->IsA<UAcUiButton>() || Part->IsA<UAcUiCheckBox>() || Part->IsA<UAcUiSlider>());
			});
			if (bHasControl && !Covered.Contains(Row))
			{
				AddError(FString::Printf(TEXT("%s: %s can't be found"), *Page.Category.ToString(), *Rows->GetChildAt(Row)->GetName()));
			}
		}
	}
	return true;
}

// #10577: a mod's hotkeys are found by the mod's name, as well as by their own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchModKeysTest, "Mattekar.UI.Settings.Search.FindsModHotkeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchModKeysTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FScopedAcModActions Installed({{TEXT("Zap"), TEXT("Zapper"), TEXT("Ctrl+Shift+F8")}});
	const FShell Shell(*this, TEXT("Interface"));
	for (const TCHAR* const Typed : {TEXT("test mod"), TEXT("zapper"), TEXT("mods")})
	{
		const TArray<FString> Rows = Shell.Search(Typed);
		TestTrue(FString::Printf(TEXT("'%s' finds its row among %s"), Typed, *FString::Join(Rows, TEXT(" "))),
			Rows.ContainsByPredicate([](const FString& Row) { return Row.Contains(TEXT("mod_TestMod_Zap")); }));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchResultsTest, "Mattekar.UI.Settings.Search.ShowsRealRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchResultsTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	const double Start = FPlatformTime::Seconds();
	Shell.Search(TEXT("f"));
	const double First = FPlatformTime::Seconds();
	Shell.Search(TEXT("fp"));
	const double Second = FPlatformTime::Seconds();
	AddInfo(FString::Printf(TEXT("first letter %.1f ms with the pages to build, the next %.1f ms, three paints each"),
		(First - Start) * 1000.0, (Second - First) * 1000.0));

	TArray<FString> Rows = Shell.Search(TEXT("fps"));
	TestTrue(TEXT("fps finds the limit"), Rows.Contains(TEXT("FrameRateLimit")) && Rows.Contains(TEXT("BackgroundFrameRateLimit")));
	TestFalse(TEXT("and not Shadows"), Rows.Contains(TEXT("ShadowQuality")));
	Rows = Shell.Search(TEXT("vsync"));
	TestTrue(TEXT("vsync"), Rows.Contains(TEXT("VSync")));

	// A player's question of 24 December (Discord), and shorter ways to ask it.
	for (const TCHAR* const Asked : {TEXT("how do i keep my inventory closed when i loot a corpse?"), TEXT("inventory loot"),
		TEXT("loot inventory closed"), TEXT("corpse"), TEXT("keep inventory closed"), TEXT("stop inventory opening when looting")})
	{
		Rows = Shell.Search(Asked);
		const int32 Place = Rows.IndexOfByKey(TEXT("OpenInventoryWhenLooting"));
		TestTrue(FString::Printf(TEXT("'%s' finds it near the top (row %d)"), Asked, Place), Place >= 0 && Place <= 4);
	}
	Rows = Shell.Search(TEXT("music qwertyzz"));
	TestTrue(TEXT("a word nothing has leaves the closest"), Rows.Contains(TEXT("MusicVolume")) &&
		FAccess::SearchIndex(*Shell.Widget).Found.bClosest);

	// A change made on a result is the page's own: pending until Apply, and Cancel takes it back.
	const bool bCommitted = Shell.Model->GetCommitted().bInvertVerticalLook;
	Rows = Shell.Search(TEXT("vertical invert"));
	TestTrue(TEXT("two words in any order"), Rows.Contains(TEXT("InvertVerticalLook")));
	UAcUiCheckBox* const Invert = Cast<UAcUiCheckBox>(Shell.Widget->WidgetTree->FindWidget(TEXT("InvertVerticalLookCheck")));
	if (TestNotNull(TEXT("its check box"), Invert))
	{
		Invert->SetIsChecked(!bCommitted);
		Invert->OnCheckStateChanged.Broadcast(!bCommitted);
		TestTrue(TEXT("the change is pending"), Shell.Model->IsDirty() &&
			Shell.Model->GetDraft().bInvertVerticalLook != bCommitted && Shell.Model->GetCommitted().bInvertVerticalLook == bCommitted);
		const UWidget* const Defaults = Shell.Widget->WidgetTree->FindWidget(TEXT("SettingsDefaults"));
		TestTrue(TEXT("Defaults, which resets every page, is off"), Defaults && !Defaults->GetIsEnabled());
		TestTrue(TEXT("the results stay"), FAccess::ShownRows(*Shell.Widget).Contains(TEXT("InvertVerticalLook")));
		Shell.Settings->CancelDraft();
		FAccess::RefreshFromModel(*Shell.Widget);
		TestTrue(TEXT("Cancel takes it back"), !Shell.Model->IsDirty() && Invert->IsChecked() == bCommitted);
	}

	// An option that is off now shows with its reason, whose own row never shows on its page.
	Rows = Shell.Search(TEXT("show helm"));
	TestTrue(TEXT("a character's option before the world"), Rows.Contains(TEXT("gameplay_show_helmUnavailable")));
	Rows = Shell.Search(TEXT("impassable"));
	TestEqual(TEXT("one of the row and its stand-in"), Rows.Contains(TEXT("CompassImpassableUnavailable")) ? 1 : 0,
		Rows.ContainsByPredicate([](const FString& Row) { return Row.StartsWith(TEXT("CompassImpassable")) &&
			!Row.EndsWith(TEXT("Unavailable")); }) ? 0 : 1);

	// Keys: by the action and by the key; a new key leaves the row there.
	Rows = Shell.Search(TEXT("jump"));
	TestTrue(TEXT("an action"), Rows.Contains(TEXT("BindingRow_movement_jump")) || Rows.ContainsByPredicate(
		[](const FString& Row) { return Row.StartsWith(TEXT("BindingRow_")) && Row.Contains(TEXT("jump")); }));
	const int32 Columns = Rows.IndexOfByKey(TEXT("BindingColumns"));
	TestTrue(TEXT("first, for its whole name"), Columns >= 0 && Columns <= 2);
	TestTrue(TEXT("right under the columns' names"), Rows.IsValidIndex(Columns + 1) && Columns > 0 &&
		Rows[Columns + 1].StartsWith(TEXT("BindingRow_")));
	Rows = Shell.Search(TEXT("space bar"));
	TestTrue(TEXT("a key finds its action"), Rows.ContainsByPredicate(
		[](const FString& Row) { return Row.StartsWith(TEXT("BindingRow_")); }));

	Rows = Shell.Search(TEXT("qwertyzz"));
	TestTrue(TEXT("nothing found"), Rows.IsEmpty());
	const UAcUiStateBlock* const State = FAccess::SearchState(*Shell.Widget);
	TestTrue(TEXT("says so"), State && State->GetVisibility() != ESlateVisibility::Collapsed &&
		State->GetTitle().ToString().Contains(TEXT("qwertyzz")));
	if (State)
	{
		State->GetActionButton()->OnClicked.Broadcast();
		TestFalse(TEXT("its button clears the search"), FAccess::IsSearching(*Shell.Widget));
		const UWidget* const Defaults = Shell.Widget->WidgetTree->FindWidget(TEXT("SettingsDefaults"));
		TestTrue(TEXT("and Defaults is on again"), Defaults && Defaults->GetIsEnabled());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchMarksTest, "Mattekar.UI.Settings.Search.MarksEveryWord",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchMarksTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	Shell.Search(TEXT("inventory loot"));
	const FAcSettingsTextMarks* const Title = FAccess::Marks(*Shell.Widget).FindByPredicate([](const FAcSettingsTextMarks& Marks)
	{
		return Marks.Shown == TEXT("Open Inventory When Looting");
	});
	TestTrue(TEXT("both words of the title are marked"), Title && Title->Ranges.Num() == 2);
	Shell.Search(TEXT(""));
	TestTrue(TEXT("no mark is left on the page"), FAccess::Marks(*Shell.Widget).IsEmpty());
	return true;
}

// A row only ACUI has shows its control in the results when the player's theme is ACUI, as on its page, else its reason.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchThemeRowsTest, "Mattekar.UI.Settings.Search.FollowsTheTheme",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchThemeRowsTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	Shell.Settings->SetPreviewSuspended(true);
	ON_SCOPE_EXIT { Shell.Settings->SetPreviewSuspended(false); };
	for (const EAcUiStyle Style : {EAcUiStyle::Acui, EAcUiStyle::Mattekar})
	{
		Shell.Settings->SetDraftUiStyle(Style);
		FAccess::RefreshFromModel(*Shell.Widget);
		const TArray<FString> Rows = Shell.Search(TEXT("compass"));
		for (const TCHAR* const Row : {TEXT("CompassImpassable"), TEXT("CompassContour")})
		{
			const bool bReason = Rows.Contains(FString(Row) + TEXT("Unavailable"));
			const bool bControl = Rows.ContainsByPredicate([Row](const FString& Shown)
			{
				return Shown.StartsWith(Row) && !Shown.EndsWith(TEXT("Unavailable"));
			});
			TestEqual(FString::Printf(TEXT("%s: its control"), Row), bControl, Style == EAcUiStyle::Acui);
			TestEqual(FString::Printf(TEXT("%s: its reason"), Row), bReason, Style != EAcUiStyle::Acui);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchPlayerWordsTest, "Mattekar.UI.Settings.Search.KnowsPlayerWords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchPlayerWordsTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	// What a player types, and the row it must bring up near the top.
	const TPair<const TCHAR*, const TCHAR*> Asked[] = {
		{TEXT("fps"), TEXT("FrameRateLimit")}, {TEXT("low fps"), TEXT("OverallQuality")},
		{TEXT("stutter"), TEXT("OverallQuality")}, {TEXT("v-sync"), TEXT("VSync")}, {TEXT("vsync"), TEXT("VSync")},
		{TEXT("tearing"), TEXT("VSync")}, {TEXT("windowed"), TEXT("DisplayMode")},
		{TEXT("second monitor"), TEXT("DisplayMode")}, {TEXT("fov"), TEXT("DefaultCameraDistance")},
		{TEXT("bloom"), TEXT("PostProcessQuality")}, {TEXT("names"), TEXT("NameplateHostiles")},
		{TEXT("health bars"), TEXT("NameplateHostiles")}, {TEXT("damage numbers"), TEXT("FloatingCombatText")},
		{TEXT("big text"), TEXT("TextScale")}, {TEXT("colorblind"), TEXT("HighContrastUi")},
		{TEXT("mouse speed"), TEXT("LookHorizontal")}, {TEXT("invert"), TEXT("InvertVerticalLook")},
		{TEXT("mute"), TEXT("EffectsVolume")}, {TEXT("helmet"), TEXT("gameplay_show_helmUnavailable")},
		{TEXT("cloak"), TEXT("gameplay_show_cloakUnavailable")}, {TEXT("snow"), TEXT("Season")},
		{TEXT("season"), TEXT("Season")}, {TEXT("pvp"), TEXT("gameplay_hear_pk_death_messagesUnavailable")},
		{TEXT("allegiance logons"), TEXT("gameplay_display_allegiance_logon_notificationsUnavailable")},
		{TEXT("vassal"), TEXT("gameplay_display_allegiance_logon_notificationsUnavailable")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Words : Asked)
	{
		const TArray<FString> Rows = Shell.Search(Words.Key);
		const int32 Place = Rows.IndexOfByKey(Words.Value);
		TestTrue(FString::Printf(TEXT("'%s' finds %s near the top: %s"), Words.Key, Words.Value,
			*FString::Join(TArrayView<const FString>(Rows).Left(12), TEXT(", "))), Place >= 0 && Place <= 6);
	}
	for (const TCHAR* const Words : {TEXT("ping"), TEXT("macro")})
	{
		AddInfo(FString::Printf(TEXT("'%s': %s"), Words, *FString::Join(Shell.Search(Words), TEXT(", "))));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchTitleLineTest, "Mattekar.UI.Settings.Search.FieldClearsTheTitle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchTitleLineTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: skipped"));
		return true;
	}
	const auto Check = [this](const FShell& Shell, const TCHAR* State)
	{
		const auto Rect = [&Shell](const TCHAR* Name)
		{
			const UWidget* const Widget = Shell.Widget->WidgetTree->FindWidget(Name);
			return Widget ? Widget->GetPaintSpaceGeometry().GetLayoutBoundingRect() : FSlateRect();
		};
		const FSlateRect Title = Rect(TEXT("SettingsTitle"));
		const FSlateRect Field = Rect(TEXT("SettingsSearch"));
		const FSlateRect Panel = Rect(TEXT("SettingsPanel"));
		TestTrue(FString::Printf(TEXT("%s: after the title"), State), Title.IsValid() && Field.Left > Title.Right);
		TestEqual(FString::Printf(TEXT("%s: at the content's end"), State), Field.Right, Panel.Right, 1.0f);
		TestEqual(FString::Printf(TEXT("%s: the title in the center"), State), (Title.Left + Title.Right) * 0.5f,
			(Panel.Left + Panel.Right) * 0.5f, 1.0f);
		TestTrue(FString::Printf(TEXT("%s: on its line"), State), Field.Top < Title.Bottom && Title.Top < Field.Bottom);
	};
	ON_SCOPE_EXIT { AcUiPresentation::ClearSessionOverride(); };
	// 1280x720 layout units: that screen at UI Scale 1.5, with the largest text.
	const TTuple<FIntPoint, float, const TCHAR*> Screens[] = {
		{FIntPoint(1920, 1080), 1.0f, TEXT("full size")}, {FIntPoint(1280, 720), 1.5f, TEXT("smallest screen")}};
	for (const TTuple<FIntPoint, float, const TCHAR*>& Screen : Screens)
	{
		AcUiPresentation::SetTextScaleOverride(Screen.Get<1>());
		const FShell Shell(*this, TEXT("Accessibility"), Screen.Get<0>());
		Check(Shell, *FString::Printf(TEXT("%s, a page"), Screen.Get<2>()));
		Shell.Search(TEXT("music qwertyzz"));
		Check(Shell, *FString::Printf(TEXT("%s, results"), Screen.Get<2>()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchLeaveTest, "Mattekar.UI.Settings.Search.LeavesAsItWas",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchLeaveTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the scroll checks are skipped"));
		return true;
	}
	const FShell Shell(*this, TEXT("Graphics"));
	const TArray<FString> Before = FAccess::ShownRows(*Shell.Widget);
	FAccess::Scroll(*Shell.Widget).SetScrollOffset(300.0f);
	Shell.Paint();
	Shell.Search(TEXT("volume"));
	TestEqual(TEXT("results start at the top"), FAccess::Scroll(*Shell.Widget).GetScrollOffset(), 0.0f);
	FAccess::RebuildRows(*Shell.Widget);
	Shell.Paint();
	TestTrue(TEXT("a rebuild keeps the search"), FAccess::ShownRows(*Shell.Widget).Contains(TEXT("MusicVolume")));

	TestTrue(TEXT("Escape is taken"), FAccess::PreviewKey(*Shell.Widget, EKeys::Escape));
	Shell.Paint();
	TestTrue(TEXT("by the search, not by Settings"), !FAccess::IsSearching(*Shell.Widget) &&
		FAccess::SearchField(*Shell.Widget).GetText().IsEmpty() && FAccess::Rows(*Shell.Widget) != nullptr);
	TestEqual(TEXT("the page is as it was"), FString::Join(FAccess::ShownRows(*Shell.Widget), TEXT(",")),
		FString::Join(Before, TEXT(",")));
	TestEqual(TEXT("where it was"), FAccess::Scroll(*Shell.Widget).GetScrollOffset(), 300.0f);
	TestTrue(TEXT("Ctrl+F goes to the field"), FAccess::PreviewKey(*Shell.Widget, EKeys::F,
		FModifierKeysState(false, false, true, false, false, false, false, false, false)));

	Shell.Search(TEXT("volume"));
	FAccess::SetCategory(*Shell.Widget, TEXT("Graphics"));
	Shell.Paint();
	TestTrue(TEXT("a category ends the search"), !FAccess::IsSearching(*Shell.Widget) &&
		FAccess::SearchField(*Shell.Widget).GetText().IsEmpty());
	TestEqual(TEXT("on its place too"), FAccess::Scroll(*Shell.Widget).GetScrollOffset(), 300.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSearchCancelTest, "Mattekar.UI.Settings.Search.CancelIsNotEscape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSearchCancelTest::RunTest(const FString&)
{
	using namespace AcSettingsSearchTests;
	const FShell Shell(*this, TEXT("Interface"));
	Shell.Settings->SetPreviewSuspended(true);
	Shell.Search(TEXT("theme"));
	Shell.Settings->SetDraftUiStyle(EAcUiStyle::Classic);
	TestTrue(TEXT("a change is pending"), Shell.Model->IsDirty());
	UAcUiButton* const Cancel = Cast<UAcUiButton>(Shell.Widget->WidgetTree->FindWidget(TEXT("SettingsCancel")));
	if (TestNotNull(TEXT("the Cancel button"), Cancel))
	{
		Cancel->OnClicked.Broadcast();
		TestTrue(TEXT("one press drops the change and leaves Settings"), !Shell.Model->IsDirty() &&
			!FAccess::IsSearching(*Shell.Widget) && !FAccess::IsShowingSettings(*Shell.Widget));
	}

	// Escape answers a pending display change, not the search its question hides. (No model: nothing is rolled back.)
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	Shell.Search(TEXT("theme"));
	FAccess::SetSubsystemModel(*Shell.Settings, nullptr);
	FAccess::SetDisplayConfirmationPending(*Shell.Settings, true);
	Shell.Widget->HandleShellEscape();
	FAccess::SetDisplayConfirmationPending(*Shell.Settings, false);
	TestFalse(TEXT("Escape passes the search by"), FAccess::IsShowingSettings(*Shell.Widget));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
