#include "AcUiTextCheck.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#include "AcHudLayoutTestViewport.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiTextCheckRulesTest,
	"Mattekar.UI.TextCheck.Rules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiTextCheckRulesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// The audit's real leaks (ADR 0046), each with the rule that must flag it.
	struct FLeakCase
	{
		const TCHAR* Text = nullptr;
		const TCHAR* Rule = nullptr;
	};
	const FLeakCase Leaks[] = {
		{TEXT("Item type: 0x00000010"), TEXT("hex_id")},
		{TEXT("Equipped: 0x5000A1B2"), TEXT("hex_id")},
		{TEXT("Villa - marker 1234567"), TEXT("internal_counter")},
		{TEXT("Inventory request 42 accepted."), TEXT("internal_counter")},
		{TEXT("Read-only in P1."), TEXT("dev_phase")},
		{TEXT("Training credit cost: %d"), TEXT("printf_placeholder")},
		{TEXT("{0} items"), TEXT("ftext_placeholder")},
		{TEXT("marker <iid>"), TEXT("angle_placeholder")},
		{TEXT("ui.inventory"), TEXT("internal_key")},
		{TEXT("AC_INVENTORY_OPERATION_ACCEPTED"), TEXT("internal_key")},
		{TEXT("CraftingSalvage"), TEXT("panel_id")},
	};
	TArray<FAcUiTextFinding> Findings;
	for (const FLeakCase& Leak : Leaks)
	{
		AcUiTextCheck::FindLeaks(Leak.Text, Findings);
		const FName Rule(Leak.Rule);
		TestTrue(FString::Printf(TEXT("'%s' is flagged %s"), Leak.Text, Leak.Rule),
			Findings.ContainsByPredicate([Rule](const FAcUiTextFinding& Finding)
			{
				return Finding.Rule == Rule;
			}));
	}
	AcUiTextCheck::FindLeaks(TEXT("Item type: 0x00000010"), Findings);
	TestTrue(TEXT("the finding carries the matched text"),
		Findings.Num() == 1 && Findings[0].Match == TEXT("0x00000010"));

	// Ordinary player text: numbers, percentages, coordinates, plain panel titles.
	const TCHAR* const Clean[] = {
		TEXT("Imported 109 keys from acclient.keymap."), TEXT("Health 120/120"), TEXT("50% chance"), TEXT("100%"), TEXT("1,250 Pyreals"),
		TEXT("Level 12"), TEXT("42.1N, 33.6E"), TEXT("Strength +10"), TEXT("Deleted in 3 days"),
		TEXT("Sell"), TEXT("Chat"), TEXT("Magic"),
	};
	for (const TCHAR* Text : Clean)
	{
		AcUiTextCheck::FindLeaks(Text, Findings);
		TestTrue(FString::Printf(TEXT("'%s' is not flagged (%s)"), Text,
			Findings.IsEmpty() ? TEXT("") : *Findings[0].Rule.ToString()), Findings.IsEmpty());
	}
	return true;
}

// ADR 0046 P3: developer jargon and all-caps text are reported, marked advisory until each
// window's UX pass asserts its text clean; the leak rules are not advisory.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiTextCheckJargonTest,
	"Mattekar.UI.TextCheck.DeveloperJargon",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiTextCheckJargonTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FStyleCase
	{
		const TCHAR* Text = nullptr;
		const TCHAR* Rule = nullptr;
	};
	const FStyleCase Style[] = {
		{TEXT("Rejected by the native client."), TEXT("jargon")},
		{TEXT("The retail client has not answered."), TEXT("jargon")},
		{TEXT("Waiting for an authoritative update"), TEXT("jargon")},
		{TEXT("Dispatch failed validation"), TEXT("jargon")},
		{TEXT("Showing the last snapshot"), TEXT("jargon")},
		{TEXT("Contract #12"), TEXT("jargon")},
		{TEXT("UST 3"), TEXT("jargon")},
		{TEXT("INVENTORY"), TEXT("all_caps")},
		{TEXT("ITEM SHORTCUTS"), TEXT("all_caps")},
		{TEXT("CIVIL"), TEXT("all_caps")},
	};
	TArray<FAcUiTextFinding> Findings;
	for (const FStyleCase& Case : Style)
	{
		AcUiTextCheck::FindLeaks(Case.Text, Findings);
		const FName Rule(Case.Rule);
		const FAcUiTextFinding* Found = Findings.FindByPredicate(
			[Rule](const FAcUiTextFinding& Finding) { return Finding.Rule == Rule; });
		if (TestNotNull(FString::Printf(TEXT("'%s' is flagged %s"), Case.Text, Case.Rule), Found))
		{
			TestTrue(FString::Printf(TEXT("'%s' is advisory"), Case.Text), Found->bAdvisory);
		}
	}
	AcUiTextCheck::FindLeaks(TEXT("IID 5000123"), Findings);
	TestTrue(TEXT("an IID read out is an internal counter"), Findings.ContainsByPredicate(
		[](const FAcUiTextFinding& Finding) { return Finding.Rule == TEXT("internal_counter"); }));
	AcUiTextCheck::FindLeaks(TEXT("Item type: 0x00000010"), Findings);
	TestTrue(TEXT("a leak rule is not advisory"), Findings.Num() == 1 && !Findings[0].bAdvisory);

	// Roman numerals, short abbreviations and sentence case pass.
	const TCHAR* const Clean[] = {
		TEXT("Strength Self VIII"), TEXT("Rank XVIII"), TEXT("Level IV"), TEXT("HP 120/120"), TEXT("Magic"),
		TEXT("Physical bags"), TEXT("Contracts"), TEXT("Select a spell for details."),
	};
	for (const TCHAR* Text : Clean)
	{
		AcUiTextCheck::FindLeaks(Text, Findings);
		TestTrue(FString::Printf(TEXT("'%s' is not flagged (%s)"), Text,
			Findings.IsEmpty() ? TEXT("") : *Findings[0].Rule.ToString()), Findings.IsEmpty());
	}
	return true;
}

// ADR 0046 P3: a painted text block wider than its box reports the pixels cut off; one that fits,
// and one that wraps to its box, report none.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiTextCheckOverflowTest,
	"Mattekar.UI.TextCheck.MeasuresOverflow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiTextCheckOverflowTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted overflow checks are skipped"));
		return true;
	}
	const FString TooLong = TEXT("A label far too long for its box");
	const FString Fits = TEXT("Fits");
	const FString Wraps = TEXT("these short words wrap onto several lines");
	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot()
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(60.0f)[SNew(STextBlock).Text(FText::FromString(TooLong))]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(400.0f)[SNew(STextBlock).Text(FText::FromString(Fits))]
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
		[
			SNew(SBox).WidthOverride(90.0f)[SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(Wraps))]
		]
	];
	// A wrapping block learns its box's width when painted, so paint the frame a few times.
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		PaintHudLayoutTestViewport(Viewport, FIntPoint(800, 600));
	}
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	AcUiTextCheck::CollectSlateRuns(Viewport.Layer.Get(), FVector2D::ZeroVector, Runs, bTruncated);
	const auto FindRun = [&Runs](const FString& Text)
	{
		return Runs.FindByPredicate([&Text](const FAcUiTextRun& Run) { return Run.Text == Text; });
	};
	const FAcUiTextRun* Long = FindRun(TooLong);
	const FAcUiTextRun* Short = FindRun(Fits);
	const FAcUiTextRun* Wrapped = FindRun(Wraps);
	if (!TestNotNull(TEXT("the long label is walked"), Long) || !TestNotNull(TEXT("the short one"), Short) ||
		!TestNotNull(TEXT("the wrapping one"), Wrapped))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("the long label reports its cut-off pixels (%d)"), Long->OverflowPx),
		Long->OverflowPx > 20);
	TestEqual(TEXT("its box is the 60-unit box"), Long->RectPx.Width(), 60);
	TestEqual(TEXT("the label that fits reports none"), Short->OverflowPx, 0);
	TestEqual(TEXT("the label that wraps reports none"), Wrapped->OverflowPx, 0);
	TestTrue(TEXT("the JSON carries overflow_px"), AcUiTextCheck::RunToJson(*Long)->HasField(TEXT("overflow_px")));
	TestFalse(TEXT("and omits it when the text fits"), AcUiTextCheck::RunToJson(*Short)->HasField(TEXT("overflow_px")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiTextCheckScrolledOutTest,
	"Mattekar.UI.TextCheck.SkipsScrolledOutStaleGeometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiTextCheckScrolledOutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	const FString BelowFold = TEXT("Below the scroll fold");
	const FString VisibleOverflow = TEXT("A visible label far too long for the available width");
	const TSharedRef<STextBlock> LowerText = SNew(STextBlock).Text(FText::FromString(BelowFold))
		.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10));
	const TSharedRef<SBox> UpperRow = SNew(SBox).HeightOverride(20.0f)
	[
		SNew(STextBlock).Text(FText::FromString(VisibleOverflow))
	];
	const TSharedRef<SScrollBox> Scroll = SNew(SScrollBox).Clipping(EWidgetClipping::ClipToBounds)
		+ SScrollBox::Slot()[UpperRow]
		+ SScrollBox::Slot()[SNew(SBox).HeightOverride(60.0f)[LowerText]];
	FHudLayoutTestViewport Viewport;
	Viewport.Layer->AddSlot().HAlign(HAlign_Left).VAlign(VAlign_Top)
	[
		SNew(SBox).WidthOverride(220.0f).HeightOverride(80.0f)[Scroll]
	];
	const auto Paint = [&]() { PaintHudLayoutTestViewport(Viewport, FIntPoint(400, 300)); };
	TArray<FAcUiTextRun> Runs;
	bool bTruncated = false;
	const auto Collect = [&]()
	{
		Runs.Reset();
		AcUiTextCheck::CollectSlateRuns(Viewport.Layer.Get(), FVector2D::ZeroVector, Runs, bTruncated);
	};
	const auto FindRun = [&Runs](const FString& Text)
	{
		return Runs.FindByPredicate([&Text](const FAcUiTextRun& Run) { return Run.Text == Text; });
	};
	Paint();
	Collect();
	if (const FAcUiTextRun* Before = FindRun(BelowFold))
	{
		TestEqual(TEXT("the lower row initially fits on screen"), Before->OverflowPx, 0);
	}
	else
	{
		AddError(TEXT("the lower row must be painted before it moves below the fold"));
		return false;
	}

	// The scroll panel now culls the lower row. Its text retains the earlier on-screen
	// geometry while prepass measures its larger font, as after a live theme/size change.
	UpperRow->SetHeightOverride(200.0f);
	LowerText->SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 40));
	Paint();
	Collect();
	TestNull(TEXT("a row below the fold is not reported from its stale geometry"), FindRun(BelowFold));
	if (const FAcUiTextRun* Visible = FindRun(VisibleOverflow))
	{
		TestTrue(TEXT("real overflow in a visible row is still reported"), Visible->OverflowPx > 20);
	}
	else
	{
		AddError(TEXT("the visible row must still be checked"));
	}

	Scroll->ScrollToEnd();
	Paint();
	Collect();
	if (const FAcUiTextRun* Returned = FindRun(BelowFold))
	{
		TestTrue(TEXT("scrolling the row back into view reports its actual overflow"), Returned->OverflowPx > 20);
	}
	else
	{
		AddError(TEXT("the lower row must return when scrolled into view"));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
