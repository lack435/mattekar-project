#include "Kit/AcUiRichTooltip.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcMagicWidget.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "AcUiTooltipPreview.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Engine/Texture2D.h"
#include "Components/Button.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P3-14 kit: the rich tooltip. Its content is lines of a few kinds (a title, subtitles,
// section headings, label-and-value rows, notes, rules); the shared tooltip surface shows it for a
// widget registered with a provider, and reads its words for tooling.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipRowsTest,
	"Mattekar.UI.Kit.RichTooltip.RowsAndPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipRowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcUiRichTooltipContent Content;
	Content.AddSeparator();
	TestTrue(TEXT("a rule never leads"), Content.IsEmpty());
	Content.AddTitle(FText::FromString(TEXT("Frost Atlan Axe")))
		.AddSubtitle(FText::FromString(TEXT("Wielded: Melee weapon")))
		.AddSeparator()
		.AddSeparator()
		.AddRow(FText::FromString(TEXT("Damage")), FText::FromString(TEXT("+4")), EAcUiTone::Positive)
		.AddNote(FText::FromString(TEXT("Forged for the Atlan guard.")));
	TestEqual(TEXT("two rules in a row are one"), Content.Lines.Num(), 5);
	TestEqual(TEXT("its words, a line each, a row as label and value"), Content.ToText().ToString(),
		FString(TEXT("Frost Atlan Axe\nWielded: Melee weapon\nDamage: +4\nForged for the Atlan guard.")));

	UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage(), TEXT("TestRichTooltip"));
	const TSharedRef<SWidget> Slate = Body->TakeWidget();
	Body->SetContent(Content);
	Slate->SlatePrepass(1.0f);
	TestTrue(TEXT("it lays its lines out"), Slate->GetDesiredSize().Y > 40.0f);
	TestTrue(TEXT("at least its readable width"), Slate->GetDesiredSize().X >= 219.0f);
	TestEqual(TEXT("the pointer passes through it"), Body->GetVisibility(), ESlateVisibility::HitTestInvisible);
	TestTrue(TEXT("and keeps what it was given"), Body->GetContent() == Content);
	return true;
}

// A Badges line: glyphs in place of words, each read by its label; an empty set adds nothing; painted, the line is
// a badge's height (the portal restriction badges, #4642 follow-up).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipBadgesTest,
	"Mattekar.UI.Kit.RichTooltip.Badges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipBadgesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcUiRichTooltipContent Content;
	Content.AddBadges({});
	TestTrue(TEXT("no badges, no line"), Content.IsEmpty());
	UTexture2D* Glyph = NewObject<UTexture2D>(GetTransientPackage());
	UTexture2D* Strike = NewObject<UTexture2D>(GetTransientPackage());
	FAcUiRichTooltipBadge First;
	First.Layers = {{Glyph, FName(TEXT("color.portal"))}, {Strike, FName(TEXT("color.negative"))}};
	First.Label = FText::FromString(TEXT("Can't be summoned"));
	FAcUiRichTooltipBadge Second = First;
	Second.Label = FText::FromString(TEXT("Can't be recalled"));
	Content.AddTitle(FText::FromString(TEXT("Portal"))).AddBadges({First, Second});
	TestEqual(TEXT("one line of two badges"), Content.Lines.Last().Badges.Num(), 2);
	TestEqual(TEXT("read by their labels"), Content.ToText().ToString(),
		FString(TEXT("Portal\nCan't be summoned, Can't be recalled")));
	FAcUiRichTooltipContent Other = Content;
	Other.Lines.Last().Badges[1].Layers[1].ColorToken = TEXT("color.warning");
	TestFalse(TEXT("a layer's colour is part of the line"), Other == Content);

	const float IconSide = AcUiKitMetrics::RichTooltipBadgeSize * FMath::Max(0.1f, AcUiPresentation::GetTextScale());
	TestTrue(TEXT("measured a badge tall"), UAcUiRichTooltip::MeasureLineHeight(Content.Lines.Last(), 200.0f) >= IconSide);
	UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage(), TEXT("TestBadgeTooltip"));
	const TSharedRef<SWidget> Slate = Body->TakeWidget();
	Body->SetContent(Content);
	Slate->SlatePrepass(1.0f);
	TestTrue(TEXT("it lays the badges out under the title"), Slate->GetDesiredSize().Y >= IconSide);
	return true;
}

// ADR 0046 P3-14c: the Accent tone (an active spell, in horn gold), a column break that starts a
// second column beside the first (never leading, never doubled, never after a rule), and a row's
// optional icon, which is part of what the line is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipColumnsTest,
	"Mattekar.UI.Kit.RichTooltip.AccentColumnsIcons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipColumnsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	for (const bool bHighContrast : {false, true})
	{
		TestTrue(TEXT("Accent is the theme's accent"), AcUiKitStyle::ToneColor(EAcUiTone::Accent, bHighContrast).Equals(
			AcTextStyle::PaletteColor(AcTextStyle::EAcPaletteRole::Accent, bHighContrast)));
		TestFalse(TEXT("and not the positive colour"), AcUiKitStyle::ToneColor(EAcUiTone::Accent, bHighContrast).Equals(
			AcUiKitStyle::ToneColor(EAcUiTone::Positive, bHighContrast)));
	}
	FAcUiRichTooltipContent Content;
	Content.AddColumnBreak();
	TestTrue(TEXT("a column break never leads"), Content.IsEmpty());
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Content.AddRow(FText::FromString(FString::Printf(TEXT("Row %d"), Index)), FText::AsNumber(Index));
	}
	const auto Measure = [](const FAcUiRichTooltipContent& Lines)
	{
		UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage());
		const TSharedRef<SWidget> Slate = Body->TakeWidget();
		Body->SetContent(Lines);
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize();
	};
	const FVector2D OneColumn = Measure(Content);
	FAcUiRichTooltipContent Split;
	for (int32 Index = 0; Index < 12; ++Index)
	{
		if (Index == 6)
		{
			Split.AddSeparator().AddColumnBreak().AddColumnBreak();
		}
		Split.AddRow(FText::FromString(FString::Printf(TEXT("Row %d"), Index)), FText::AsNumber(Index));
	}
	TestEqual(TEXT("one break, and the rule before it dropped"), Split.Lines.Num(), 13);
	TestEqual(TEXT("it is where it was added"), Split.Lines[6].Kind, EAcUiRichTooltipLineKind::ColumnBreak);
	TestEqual(TEXT("it adds no words"), Split.ToText().ToString(), Content.ToText().ToString());
	const FVector2D TwoColumns = Measure(Split);
	TestTrue(TEXT("two columns sit side by side: wider"), TwoColumns.X > OneColumn.X * 1.5);
	TestTrue(TEXT("and shorter"), TwoColumns.Y < OneColumn.Y * 0.7);
	TestTrue(TEXT("each column is no wider than one tooltip"), TwoColumns.X <=
		2.0 * 360.0 * AcUiPresentation::GetTextScale() + 40.0);

	FAcUiRichTooltipContent WithIcon;
	WithIcon.AddRow(FText::FromString(TEXT("Blood Drinker VI")), FText::FromString(TEXT("Active")), EAcUiTone::Accent,
		UTexture2D::CreateTransient(4, 4));
	FAcUiRichTooltipContent WithoutIcon;
	WithoutIcon.AddRow(FText::FromString(TEXT("Blood Drinker VI")), FText::FromString(TEXT("Active")), EAcUiTone::Accent);
	TestTrue(TEXT("a row's icon is part of the line"), WithIcon != WithoutIcon);
	TestTrue(TEXT("an icon row lays out"), Measure(WithIcon).X >= Measure(WithoutIcon).X);

	// #3174: a note's emphasised words (a key's name) are part of the line and only recolour it: it lays
	// out exactly as the plain note does, so a builder's measure of it still holds.
	const FText Hint = FText::FromString(TEXT("Hold Ctrl for more detail."));
	FAcUiRichTooltipContent Emphasised;
	Emphasised.AddNote(Hint, EAcUiTone::Muted, FText::FromString(TEXT("Ctrl")));
	FAcUiRichTooltipContent Plain;
	Plain.AddNote(Hint);
	TestTrue(TEXT("the emphasis is part of the line"), Emphasised != Plain);
	TestEqual(TEXT("its words are the note's"), Emphasised.ToText().ToString(), Plain.ToText().ToString());
	TestEqual(TEXT("and it lays out as the plain note"), Measure(Emphasised), Measure(Plain));
	return true;
}

// #2238: what a builder fits a tall tooltip with. A column measure narrows the columns (their lines wrap
// at it); a line's measured height is the height Slate lays it out at; a note shortened to N lines is cut
// at a word with "..." and takes no more than N; one that fits is left alone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipFitTest,
	"Mattekar.UI.Kit.RichTooltip.MeasureAndShorten",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipFitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	const auto Measure = [](const FAcUiRichTooltipContent& Lines)
	{
		UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage());
		const TSharedRef<SWidget> Slate = Body->TakeWidget();
		Body->SetContent(Lines);
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize();
	};
	const FText Long = FText::FromString(TEXT("Increases the wielder's resistance to magical attack and the power of every ward "
		"it bears, and the strength of each blow it lands on the enemies of the Atlan guard for as long as it is wielded."));
	for (const float Scale : {1.0f, 1.5f})
	{
		AcUiPresentation::SetTextScaleOverride(Scale);
		FAcUiRichTooltipContent Content;
		Content.AddTitle(FText::FromString(TEXT("Legendary Frost Atlan Battle Axe of the Deep")))
			.AddSubtitle(FText::FromString(TEXT("Wielded: Melee weapon")))
			.AddRow(FText::FromString(TEXT("Damage")), FText::FromString(TEXT("13.5-27, slashing")))
			.AddSeparator()
			.AddSection(FText::FromString(TEXT("Spells")))
			.AddRow(FText::FromString(TEXT("Blood Drinker VI")), FText::FromString(TEXT("Active")), EAcUiTone::Accent,
				UTexture2D::CreateTransient(4, 4))
			.AddNote(Long);
		const float Width = UAcUiRichTooltip::GetDefaultColumnWidth();
		double Estimated = 0.0;
		for (const FAcUiRichTooltipLine& Line : Content.Lines)
		{
			Estimated += UAcUiRichTooltip::MeasureLineHeight(Line, Width);
		}
		const double Laid = Measure(Content).Y;
		TestTrue(FString::Printf(TEXT("Text Scale %.1f: the measured height is Slate's (%.1f vs %.1f)"), Scale, Estimated, Laid),
			FMath::Abs(Estimated - Laid) <= 2.0 + Laid * 0.02);

		FAcUiRichTooltipContent Narrow = Content;
		Narrow.ColumnMeasure = 240.0f;
		TestTrue(TEXT("a narrower measure is part of the content"), Narrow != Content);
		const FVector2D NarrowSize = Measure(Narrow);
		TestTrue(FString::Printf(TEXT("Text Scale %.1f: a narrower measure narrows the column (%.0f)"), Scale, NarrowSize.X),
			NarrowSize.X <= 240.0f * Scale + 1.0f && NarrowSize.X < Measure(Content).X);
		TestTrue(TEXT("and its lines wrap at it: taller"), NarrowSize.Y > Laid);

		FAcUiRichTooltipLine Note;
		Note.Kind = EAcUiRichTooltipLineKind::Note;
		Note.Text = Long;
		const float OneLine = UAcUiRichTooltip::MeasureLineHeight(FAcUiRichTooltipLine{EAcUiRichTooltipLineKind::Note,
			FText::FromString(TEXT("Short.")), FText::GetEmpty(), EAcUiTone::Muted}, Width);
		TestTrue(TEXT("the long note wraps past two lines"), UAcUiRichTooltip::MeasureLineHeight(Note, Width) > OneLine * 2.5f);
		Note.Text = UAcUiRichTooltip::ShortenNote(Long, 2, Width);
		const FString Shortened = Note.Text.ToString();
		TestTrue(TEXT("shortened, it ends in ..."), Shortened.EndsWith(TEXT("...")) &&
			Long.ToString().StartsWith(Shortened.LeftChop(3)));
		TestTrue(TEXT("and takes two lines"), UAcUiRichTooltip::MeasureLineHeight(Note, Width) <= OneLine * 2.0f + 2.0f);
		FAcUiRichTooltipContent Two;
		Two.Lines.Add(Note);
		TestTrue(TEXT("as Slate lays it out"), Measure(Two).Y <= OneLine * 2.0f + 2.0f);
		TestTrue(TEXT("a note that fits is left alone"),
			UAcUiRichTooltip::ShortenNote(FText::FromString(TEXT("Short.")), 1, Width).ToString() == TEXT("Short."));
	}
	return true;
}

// #7751: in a body filling a frame (the target frame's Details) a row's label and value share the width by what each
// needs, so a short label leaves its long value one line ("Bludgeoning" beside "Above average (528)" wrapped in two
// halves before); a pair too long for one line still wraps, the shorter side keeping its width.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipFillSplitTest,
	"Mattekar.UI.Kit.RichTooltip.FillSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipFillSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	const auto Height = [](const TCHAR* Label, const TCHAR* Value)
	{
		UAcUiRichTooltip* Body = NewObject<UAcUiRichTooltip>(GetTransientPackage());
		const TSharedRef<SWidget> Slate = Body->TakeWidget();
		Body->SetFillsWidth(true);
		Body->SetFillWidth(280.0f);
		FAcUiRichTooltipContent Content;
		Content.AddRow(FText::FromString(Label), FText::FromString(Value));
		Body->SetContent(Content);
		Slate->SlatePrepass(1.0f);
		return Slate->GetDesiredSize().Y;
	};
	const double OneLine = Height(TEXT("Slashing"), TEXT("528"));
	TestTrue(TEXT("a short label leaves a long value one line"),
		FMath::Abs(Height(TEXT("Bludgeoning"), TEXT("Above average (528)")) - OneLine) <= 1.0);
	TestTrue(TEXT("and keeps its own words on one line"),
		FMath::Abs(Height(TEXT("Mana cost"), TEXT("1 point per 30 seconds")) - OneLine) <= 1.0);
	TestTrue(TEXT("a pair too long for one line still wraps"), Height(TEXT("Requirements to activate its magic"),
		TEXT("Arcane Lore 300 and Mana Conversion 250")) > OneLine * 1.5);

	using Split = FVector2f;
	const Split Fits = UAcUiRichTooltip::SplitRowWidths(200.0f, 60.0f, 100.0f);
	TestTrue(TEXT("both fit: the label its width, the value the rest"), Fits.X < 70.0f && Fits.X + Fits.Y == 200.0f);
	const Split LongLabel = UAcUiRichTooltip::SplitRowWidths(200.0f, 160.0f, 40.0f);
	TestTrue(TEXT("a long label, a short value: the value keeps its width"), LongLabel.Y < 50.0f && LongLabel.Y >= 40.0f &&
		LongLabel.X + LongLabel.Y == 200.0f);
	const Split BothLong = UAcUiRichTooltip::SplitRowWidths(200.0f, 160.0f, 160.0f);
	TestTrue(TEXT("both long: half each"), BothLong.X == 100.0f && BothLong.Y == 100.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitRichTooltipSurfaceTest,
	"Mattekar.UI.Kit.RichTooltip.SharedSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitRichTooltipSurfaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	// Any window's button is a source: Magic's next-page button, in a world with a viewport.
	UAcMagicWidget* Host = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("a host window"), Host))
	{
		return false;
	}
	Host->AddToViewport();
	ON_SCOPE_EXIT { Host->RemoveFromParent(); };
	UButton* Source = Cast<UButton>(Host->WidgetTree->FindWidget(TEXT("MagicNext")));
	if (!TestNotNull(TEXT("its button"), Source))
	{
		return false;
	}
	int32 Asked = 0;
	UAcTooltipWidget::ApplyRich(Source, FAcUiRichTooltipProvider::CreateLambda([&Asked]()
	{
		++Asked;
		FAcUiRichTooltipContent Content;
		Content.AddTitle(FText::FromString(TEXT("Healing Kit"))).AddRow(FText::FromString(TEXT("Uses")),
			FText::AsNumber(Asked));
		return Content;
	}));
	TestEqual(TEXT("registering asks for nothing"), Asked, 0);
	TestEqual(TEXT("its words are the provider's, built when read"), UAcTooltipWidget::GetText(Source).ToString(),
		FString(TEXT("Healing Kit\nUses: 1")));
	TestEqual(TEXT("each read asks again"), UAcTooltipWidget::GetRichContent(Source).Lines.Num(), 2);
	UAcTooltipWidget::Apply(Source, FText::FromString(TEXT("Plain words")));
	TestEqual(TEXT("plain text replaces it"), UAcTooltipWidget::GetText(Source).ToString(), FString(TEXT("Plain words")));
	TestTrue(TEXT("and it is no longer rich"), UAcTooltipWidget::GetRichContent(Source).IsEmpty());
	UAcTooltipWidget::ApplyRich(Source, FAcUiRichTooltipProvider());
	TestTrue(TEXT("an unbound provider clears it"), UAcTooltipWidget::GetText(Source).IsEmpty());
#if !UE_BUILD_SHIPPING
	if (FApp::CanEverRender())
	{
		UAcTooltipWidget::ApplyRich(Source, FAcUiRichTooltipProvider::CreateLambda([]()
		{
			FAcUiRichTooltipContent Content;
			Content.AddTitle(FText::FromString(TEXT("Healing Kit")));
			return Content;
		}));
		AcUiTooltipPreview::FPreview Preview;
		TestNull(TEXT("ac_ui tooltip renders it"), AcUiTooltipPreview::Render(*Source, Preview));
		TestTrue(TEXT("as the shared surface's"), FString(Preview.Source) == TEXT("shared") &&
			Preview.Text.Contains(TEXT("Healing Kit")) && Preview.SizePx.X > 0);

		// Full detail (Ctrl held): a provider that reads IsFullDetailHeld shows more in a full-detail preview.
		UAcTooltipWidget::ApplyRich(Source, FAcUiRichTooltipProvider::CreateLambda([]()
		{
			FAcUiRichTooltipContent Content;
			Content.AddTitle(FText::FromString(TEXT("Healing Kit")));
			if (UAcTooltipWidget::IsFullDetailHeld())
			{
				Content.AddNote(FText::FromString(TEXT("Restores health when used.")));
			}
			return Content;
		}));
		const bool bCtrlDown = FSlateApplication::Get().GetModifierKeys().IsControlDown();
		AcUiTooltipPreview::FPreview Full;
		TestNull(TEXT("a full-detail preview renders"), AcUiTooltipPreview::Render(*Source, Full, true));
		TestTrue(TEXT("with the full detail"), Full.Text.Contains(TEXT("Restores health")));
		TestTrue(TEXT("and its words read the same"),
			UAcTooltipWidget::GetText(Source, true).ToString().Contains(TEXT("Restores health")));
		if (!bCtrlDown)
		{
			AcUiTooltipPreview::FPreview Plain;
			TestNull(TEXT("a plain preview renders"), AcUiTooltipPreview::Render(*Source, Plain));
			TestFalse(TEXT("without it"), Plain.Text.Contains(TEXT("Restores health")));
			TestTrue(TEXT("taller with it"), Full.SizePx.Y > Plain.SizePx.Y);
			TestFalse(TEXT("full detail ends with the preview"), UAcTooltipWidget::IsFullDetailHeld());
		}
	}
#endif
	return true;
}

// A world's shared tooltip created before the world has a player controller still builds its
// panel. UE runs NativeOnInitialized only with a player context, and a packaged game builds a kit
// window on its first frame: a tooltip created then had no panel, and no kit tooltip ever showed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTooltipWithoutPlayerTest,
	"Mattekar.UI.Kit.RichTooltip.SurfaceWithoutPlayer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTooltipWithoutPlayerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcTooltipWidget* Tooltip = CreateWidget<UAcTooltipWidget>(Viewport.World, UAcTooltipWidget::StaticClass());
	if (!TestNotNull(TEXT("a tooltip surface"), Tooltip))
	{
		return false;
	}
	TestFalse(TEXT("its world has no player (the case under test)"), Tooltip->GetPlayerContext().IsValid());
	TestNotNull(TEXT("it built its panel all the same"),
		Tooltip->WidgetTree != nullptr ? Tooltip->WidgetTree->FindWidget(TEXT("TooltipPanel")) : nullptr);
	TestNotNull(TEXT("as its tree's root layer"),
		Tooltip->WidgetTree != nullptr ? Tooltip->WidgetTree->RootWidget.Get() : nullptr);
	return true;
}

// #9506: the pad's mark is drawn over everything, so a tooltip that overlapped it lost its last line of words.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitTooltipClearOfMarkTest,
	"Mattekar.UI.Kit.RichTooltip.StandsClearOfTheGamepadMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitTooltipClearOfMarkTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FVector2D Screen(1000.0, 600.0);
	const FVector2D Size(300.0, 100.0);
	const auto Place = [&Screen, &Size](const FVector2D& Pointer, const FBox2D& Mark)
	{
		const FVector2D At = UAcTooltipWidget::FindPlaceByPointer(Pointer, Size, Screen, Mark);
		return FBox2D(At, At + Size);
	};
	const FBox2D Row(FVector2D(100.0, 280.0), FVector2D(500.0, 320.0));
	const FBox2D Over = Place(Row.GetCenter(), Row);
	TestTrue(TEXT("over a marked row"), Over.Max.Y < Row.Min.Y && Over.Min.Y > 0.0);
	const FBox2D TopRow(FVector2D(100.0, 60.0), FVector2D(500.0, 100.0));
	TestTrue(TEXT("under one near the top"), Place(TopRow.GetCenter(), TopRow).Min.Y > TopRow.Max.Y);
	const FBox2D Tall(FVector2D(100.0, 20.0), FVector2D(500.0, 580.0));
	TestTrue(TEXT("by the pointer where neither side has room"),
		Place(Tall.GetCenter(), Tall).Equals(Place(Tall.GetCenter(), FBox2D(ForceInit))));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
