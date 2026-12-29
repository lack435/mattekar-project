#include "AcPreWorldScreen.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcPreWorldDomain.h"
#include "AcPreWorldScreenTestFixture.h"
#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitGlyphs.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSection.h"
#include "Util/AcConsoleVariableOverride.h"

#include "Components/ScrollBox.h"
#include "Components/TextBlock.h"
#include "Containers/Ticker.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/StrongObjectPtr.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// #2155: the creator's Skills page is retail's: four collapsible sections of skill rows, each with its score,
// its credits and its own lower and raise buttons, over a detail box for the selected skill. The fixture's
// skills (OpenCreation): Axe untrained, Bow trained, Arcane Lore trained by the heritage, Life Magic
// untrained and unusable so, with 12 of 50 credits left.

namespace AcPreWorldSkillsTests
{
	using namespace AcPreWorldScreenTests;

	/** A section's row names, in order (the overlays: CreationSkill<id>Row). */
	FString SectionRows(const UAcPreWorldScreen& Screen, const TCHAR* Section)
	{
		return ChildNames(Screen, *(FString(Section) + TEXT("Rows")));
	}

	FString Cell(const UAcPreWorldScreen& Screen, const TCHAR* Row, int32 Column)
	{
		const UAcUiListRow* Found = Find<UAcUiListRow>(Screen, Row);
		return Found ? Found->GetCellText(Column).ToString() : TEXT("?");
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSkillsPageTest,
	"Mattekar.UI.PreWorld.SkillsPage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSkillsPageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldSkillsTests;
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(*Domain->GetModel());
	Click(*Screen, PageButtons[2]);

	// Retail's sections, no choice steppers.
	TestEqual(TEXT("no steppers"), FAcPreWorldScreenTestAccess::StepperCount(*Screen), 0);
	TestEqual(TEXT("a header over four sections, in retail's order"), ChildNames(*Screen, TEXT("PreWorldCreationSteps")),
		FString(TEXT("CreationSkillHeader,CreationSectionSpecialized,CreationSectionTrained,")
			TEXT("CreationSectionUsableUntrained,CreationSectionUnusableUntrained")));
	TestEqual(TEXT("trained: Arcane Lore and Bow, by name"), SectionRows(*Screen, TEXT("CreationSectionTrained")),
		FString(TEXT("CreationSkill2Row,CreationSkill1Row")));
	TestEqual(TEXT("usable untrained: Axe"), SectionRows(*Screen, TEXT("CreationSectionUsableUntrained")),
		FString(TEXT("CreationSkill0Row")));
	TestEqual(TEXT("unusable untrained: Life Magic (minimum class 2)"),
		SectionRows(*Screen, TEXT("CreationSectionUnusableUntrained")), FString(TEXT("CreationSkill3Row")));
	const UAcUiSection* Trained = Find<UAcUiSection>(*Screen, TEXT("CreationSectionTrained"));
	TestTrue(TEXT("each section counts its skills"), Trained && Trained->GetCount() == 2);

	// Each row: its name, score, refund and cost. Arcane Lore: Focus 90 / 3 + 5 trained; the heritage keeps it
	// trained, and specializing it costs 2 (its heritage entry's {0, 2}).
	TestEqual(TEXT("a row reads its name"), Cell(*Screen, TEXT("CreationSkill2"), 0), FString(TEXT("Arcane Lore")));
	TestEqual(TEXT("its score"), Cell(*Screen, TEXT("CreationSkill2"), 1), FString(TEXT("35")));
	TestEqual(TEXT("no refund: the heritage trains it"), Cell(*Screen, TEXT("CreationSkill2"), 3), FString(TEXT("--")));
	TestEqual(TEXT("specializing costs 2"), Cell(*Screen, TEXT("CreationSkill2"), 5), FString(TEXT("2")));
	TestFalse(TEXT("its lower button is off"), IsEnabled(*Screen, TEXT("CreationSkill2Lower")));
	TestTrue(TEXT("its raise button is on"), IsEnabled(*Screen, TEXT("CreationSkill2Raise")));
	TestEqual(TEXT("an unusable untrained skill scores 0"), Cell(*Screen, TEXT("CreationSkill3"), 1), FString(TEXT("0")));
	TestEqual(TEXT("Axe trains for 6"), Cell(*Screen, TEXT("CreationSkill0"), 5), FString(TEXT("6")));

	// The detail box: a hint, then the selected skill and why a button is off.
	TestTrue(TEXT("the detail box shows under the list"), IsShown(*Screen, TEXT("CreationSkillDetail")));
	TestEqual(TEXT("with nothing selected it explains"), TextOf(*Screen, TEXT("CreationSkillDetailTitle")),
		FString(TEXT("Skills")));
	Click(*Screen, TEXT("CreationSkill2"));
	const UAcUiListRow* ArcaneLore = Find<UAcUiListRow>(*Screen, TEXT("CreationSkill2"));
	TestTrue(TEXT("a row click selects it"), ArcaneLore && ArcaneLore->IsSelected());
	TestEqual(TEXT("the detail names it"), TextOf(*Screen, TEXT("CreationSkillDetailTitle")), FString(TEXT("Arcane Lore")));
	const FString Detail = TextOf(*Screen, TEXT("CreationSkillDetailText"));
	TestTrue(FString::Printf(TEXT("with its score, bonus, formula and description (%s)"), *Detail),
		Detail.Contains(TEXT("Score 35")) && Detail.Contains(TEXT("Training bonus +5")) &&
		Detail.Contains(TEXT("Formula: Focus / 3")) && Detail.Contains(TEXT("magical power")));
	TestEqual(TEXT("and why it cannot be lowered"), TextOf(*Screen, TEXT("CreationSkillDetailReason")),
		FString(TEXT("Your heritage trains this skill.")));

	// A raise moves Axe to Trained at once (the draft), spends its 6 credits, and selects it.
	Click(*Screen, TEXT("CreationSkill0Raise"));
	TestEqual(TEXT("Axe moves to Trained"), SectionRows(*Screen, TEXT("CreationSectionTrained")),
		FString(TEXT("CreationSkill2Row,CreationSkill0Row,CreationSkill1Row")));
	TestEqual(TEXT("and leaves usable untrained empty"), ChildCount(*Screen, TEXT("CreationSectionUsableUntrainedRows")), 0);
	const UAcUiListRow* Axe = Find<UAcUiListRow>(*Screen, TEXT("CreationSkill0"));
	TestTrue(TEXT("the raised skill is selected"), Axe && Axe->IsSelected() && ArcaneLore && !ArcaneLore->IsSelected());
	TestTrue(TEXT("its row now refunds 6 and specializes for 4"), Cell(*Screen, TEXT("CreationSkill0"), 3) == TEXT("6") &&
		Cell(*Screen, TEXT("CreationSkill0"), 5) == TEXT("4"));
	TestTrue(FString::Printf(TEXT("the credits line follows (%s)"), *TextOf(*Screen, TEXT("PreWorldCapacity"))),
		TextOf(*Screen, TEXT("PreWorldCapacity")).Contains(TEXT("Skills: 6 remaining of 50")));

	// Life Magic costs 16 to train: its raise is off, and the detail says why.
	TestFalse(TEXT("an unaffordable raise is off"), IsEnabled(*Screen, TEXT("CreationSkill3Raise")));
	Click(*Screen, TEXT("CreationSkill3"));
	TestEqual(TEXT("not enough credits"), TextOf(*Screen, TEXT("CreationSkillDetailReason")),
		FString(TEXT("Not enough credits.")));
	TestTrue(TEXT("and it says it can't be used untrained"),
		TextOf(*Screen, TEXT("CreationSkillDetailText")).Contains(TEXT("until it is trained")));

	// Lowering walks Axe back.
	Click(*Screen, TEXT("CreationSkill0Lower"));
	TestEqual(TEXT("a lower moves it back"), SectionRows(*Screen, TEXT("CreationSectionUsableUntrained")),
		FString(TEXT("CreationSkill0Row")));
	// A skill moved into a collapsed section opens it, so the row the player is acting on stays in sight.
	if (UAcUiSection* TrainedSection = Find<UAcUiSection>(*Screen, TEXT("CreationSectionTrained")))
	{
		TrainedSection->Toggle();
		Click(*Screen, TEXT("CreationSkill0Raise"));
		TestTrue(TEXT("raising into a collapsed section opens it"), TrainedSection->IsExpanded());
		Click(*Screen, TEXT("CreationSkill0Lower"));
	}

	// Sections collapse (not kept: a new creator opens expanded); the rows stay laid out under them.
	if (UAcUiSection* Unusable = Find<UAcUiSection>(*Screen, TEXT("CreationSectionUnusableUntrained")))
	{
		Unusable->Toggle();
		TestFalse(TEXT("a header click collapses its section"), Unusable->IsExpanded());
		OpenCreation(*Domain->GetModel());
		TestFalse(TEXT("and an echo keeps it collapsed"), Unusable->IsExpanded());
		PublishRoster(*Domain->GetModel());
		OpenCreation(*Domain->GetModel());
		Click(*Screen, PageButtons[2]);
		TestTrue(TEXT("a new creator opens it again"), Unusable->IsExpanded());
	}

	// While a heritage edit settles, the buttons hold their settled states (review 16).
	const bool bAxeRaise = IsEnabled(*Screen, TEXT("CreationSkill0Raise"));
	Screen->AdjustCreationField(EAcPreWorldCreationField::Heritage, 0, 1);
	TestEqual(TEXT("a pending heritage holds the raise as it was"), IsEnabled(*Screen, TEXT("CreationSkill0Raise")),
		bAxeRaise);
	TestFalse(TEXT("and the locked lower stays off"), IsEnabled(*Screen, TEXT("CreationSkill2Lower")));

	// Another page puts the choice rows back.
	Click(*Screen, PageButtons[1]);
	TestEqual(TEXT("the profession page's rows return"), FAcPreWorldScreenTestAccess::StepperCount(*Screen), 7);
	TestFalse(TEXT("and the skills' detail box goes"), IsShown(*Screen, TEXT("CreationSkillDetail")));
	return true;
}

// The skill rows' buttons on the keyboard: Down and Up move from row to row through the expanded sections,
// keeping the side, Left and Right between a row's two, and focusing a button selects its skill. A press
// that moves the row to another section keeps the keyboard on it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSkillsKeyboardTest,
	"Mattekar.UI.PreWorld.SkillsKeyboard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSkillsKeyboardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldSkillsTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the pre-world screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	UAcPreWorldModel& Model = *Domain->GetModel();
	PublishRoster(Model);
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(Model);
	Click(*Screen, PageButtons[2]);
	Host.Prepass();
	const auto Focused = [Screen]() { return Screen->GetFocusedControlName(); };
	const auto Press = [](const FKey& Key)
	{
		FAcUiSlateTestHost::PressKey(Key, FModifierKeysState());
	};
	const auto Selected = [Screen](const TCHAR* Row)
	{
		const UAcUiListRow* Found = Find<UAcUiListRow>(*Screen, Row);
		return Found && Found->IsSelected();
	};

	if (UWidget* Name = Find<UWidget>(*Screen, TEXT("CreationName")))
	{
		Name->SetKeyboardFocus();
	}
	Press(EKeys::Down);
	TestEqual(TEXT("Down from the name: Arcane Lore's raise (its lower is off)"), Focused(),
		FString(TEXT("CreationSkill2Raise")));
	TestTrue(TEXT("which selects it"), Selected(TEXT("CreationSkill2")));
	Press(EKeys::Down);
	TestEqual(TEXT("Down keeps the side: Bow's raise"), Focused(), FString(TEXT("CreationSkill1Raise")));
	TestTrue(TEXT("and selects Bow"), Selected(TEXT("CreationSkill1")) && !Selected(TEXT("CreationSkill2")));
	Press(EKeys::Left);
	TestEqual(TEXT("Left: its lower"), Focused(), FString(TEXT("CreationSkill1Lower")));
	// Enter untrains Bow: it moves to Usable untrained once Slate lets the key go, and the keyboard follows it
	// to its raise (untrained, it has nothing lower).
	Press(EKeys::Enter);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	Host.Prepass();
	TestEqual(TEXT("Bow moves to usable untrained"), SectionRows(*Screen, TEXT("CreationSectionUsableUntrained")),
		FString(TEXT("CreationSkill0Row,CreationSkill1Row")));
	TestEqual(TEXT("and keeps the keyboard"), Focused(), FString(TEXT("CreationSkill1Raise")));
	Press(EKeys::Up);
	TestEqual(TEXT("Up: Axe, the row above it now"), Focused(), FString(TEXT("CreationSkill0Raise")));
	// A move kept for the next tick rebuilds whatever page shows by then: leaving the page first wins.
	Press(EKeys::Enter);
	Click(*Screen, PageButtons[1]);
	FTSTicker::GetCoreTicker().Tick(0.0f);
	TestEqual(TEXT("the profession page keeps its rows"), FAcPreWorldScreenTestAccess::StepperCount(*Screen), 7);
	TestFalse(TEXT("and the skills do not come back"), IsShown(*Screen, TEXT("CreationSkillDetail")));
	return true;
}

// Review 18: a skill's lower and raise buttons are down and up arrows, and each credit number (what lowering
// refunds, what raising costs) stands clear of the button before it and the one after, at Text Scale 1.0 and 1.5,
// at 1280x720 and UI Scale 1.0 and 1.25 (before, the number sat 8 units after its button: "the 2 ... is up
// against the - box").
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSkillCreditsSpacingTest,
	"Mattekar.UI.PreWorld.SkillCreditsClearOfButtons",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSkillCreditsSpacingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldSkillsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted spacing checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	// The least clear room between a credit number and a button, in layout units.
	constexpr float MinimumGap = 14.0f;
	for (const float UiScale : {1.0f, 1.25f})
	{
		for (const float TextScale : {1.0f, 1.5f})
		{
			AcUiPresentation::SetTextScaleOverride(TextScale);
			FHudLayoutTestViewport Viewport;
			UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
			if (Screen == nullptr)
			{
				return false;
			}
			ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
			UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
			PublishRoster(*Domain->GetModel());
			Screen->SetPreWorldDomain(Domain);
			PublishSkillDefinitions(*Domain);
			OpenCreation(*Domain->GetModel());
			Click(*Screen, PageButtons[2]);
			FFramePainter Painter(FIntPoint(1280, 720));
			Painter.Scale = UiScale;
			TArray<FColor> Pixels;
			for (int32 Paint = 0; Paint < 6; ++Paint)
			{
				Pixels.Reset();
				Painter.Paint(Viewport, Pixels);
			}
			const FString Where = FString::Printf(TEXT("UI Scale %.2f, Text Scale %.1f"), UiScale, TextScale);
			if (!TestEqual(FString::Printf(TEXT("%s: the frame painted"), *Where), Pixels.Num(),
				Painter.Size.X * Painter.Size.Y))
			{
				continue;
			}
			const double Gap = MinimumGap * UiScale;
			// The painted ink between two x positions on a button's middle band: the columns whose pixels differ
			// from the row's plate (sampled just after Start) by more than antialiasing does.
			const auto InkSpan = [&Pixels, &Painter](const FGeometry& Band, int32 Start, int32 End, int32& OutLeft,
				int32& OutRight)
			{
				const int32 Top = FMath::RoundToInt(Band.GetAbsolutePosition().Y + Band.GetAbsoluteSize().Y * 0.25);
				const int32 Bottom = FMath::RoundToInt(Band.GetAbsolutePosition().Y + Band.GetAbsoluteSize().Y * 0.75);
				OutLeft = INDEX_NONE;
				OutRight = INDEX_NONE;
				if (Start < 0 || End >= Painter.Size.X || Top < 0 || Bottom >= Painter.Size.Y || End - Start < 4)
				{
					return;
				}
				const FColor Plate = Pixels[((Top + Bottom) / 2) * Painter.Size.X + Start + 1];
				for (int32 X = Start + 2; X < End; ++X)
				{
					for (int32 Y = Top; Y <= Bottom; ++Y)
					{
						const FColor Pixel = Pixels[Y * Painter.Size.X + X];
						if (FMath::Abs(Pixel.R - Plate.R) + FMath::Abs(Pixel.G - Plate.G) + FMath::Abs(Pixel.B - Plate.B) > 90)
						{
							OutLeft = OutLeft == INDEX_NONE ? X : OutLeft;
							OutRight = X;
							break;
						}
					}
				}
			};
			UScrollBox* List = Find<UScrollBox>(*Screen, TEXT("PreWorldRosterScroll"));
			int32 Checked = 0;
			// Axe (0) refunds nothing and trains for 6; Bow (1) refunds 6 and specializes for 6; Arcane Lore (2): "--", 2.
			for (const int32 SkillId : {0, 1, 2})
			{
				const FString Stem = FString::Printf(TEXT("CreationSkill%d"), SkillId);
				const UAcUiButton* Lower = Find<UAcUiButton>(*Screen, *(Stem + TEXT("Lower")));
				const UAcUiButton* Raise = Find<UAcUiButton>(*Screen, *(Stem + TEXT("Raise")));
				UWidget* Row = Find<UWidget>(*Screen, *Stem);
				if (!TestNotNull(FString::Printf(TEXT("%s: %s has its buttons"), *Where, *Stem), Lower) || !Raise || !Row)
				{
					continue;
				}
				// The list scrolls at the larger scales: bring the row into view and paint it there.
				if (List)
				{
					List->ScrollWidgetIntoView(Row, false, EDescendantScrollDestination::Center);
				}
				for (int32 Paint = 0; Paint < 3; ++Paint)
				{
					Pixels.Reset();
					Painter.Paint(Viewport, Pixels);
				}
				const FGeometry& ListGeometry = List ? List->GetCachedGeometry() : Row->GetCachedGeometry();
				const double RowTop = Row->GetCachedGeometry().GetAbsolutePosition().Y;
				const double RowBottom = RowTop + Row->GetCachedGeometry().GetAbsoluteSize().Y;
				TestTrue(FString::Printf(TEXT("%s: %s shows whole in the list"), *Where, *Stem), Pixels.Num() ==
					Painter.Size.X * Painter.Size.Y && RowBottom - RowTop >= 1.0 &&
					RowTop >= ListGeometry.GetAbsolutePosition().Y - 0.5 &&
					RowBottom <= ListGeometry.GetAbsolutePosition().Y + ListGeometry.GetAbsoluteSize().Y + 0.5);
				const UTextBlock* LowerLabel = Lower->GetLabelText();
				const UTextBlock* RaiseLabel = Raise->GetLabelText();
				TestTrue(FString::Printf(TEXT("%s: %s's buttons are a down and an up arrow"), *Where, *Stem),
					LowerLabel && RaiseLabel && Lower->GetLabel().ToString() == TEXT(">") &&
					Raise->GetLabel().ToString() == TEXT("<") &&
					LowerLabel->GetRenderTransformAngle() == AcUiKitGlyphs::StepTurnDegrees &&
					RaiseLabel->GetRenderTransformAngle() == AcUiKitGlyphs::StepTurnDegrees);
				const FGeometry& LowerGeometry = Lower->GetCachedGeometry();
				const FGeometry& RaiseGeometry = Raise->GetCachedGeometry();
				const FGeometry& RowGeometry = Row->GetCachedGeometry();
				const int32 LowerRight = FMath::CeilToInt(LowerGeometry.GetAbsolutePosition().X + LowerGeometry.GetAbsoluteSize().X);
				const int32 RaiseLeft = FMath::FloorToInt(RaiseGeometry.GetAbsolutePosition().X);
				const int32 RaiseRight = FMath::CeilToInt(RaiseGeometry.GetAbsolutePosition().X + RaiseGeometry.GetAbsoluteSize().X);
				// The row's own edge is 1 px; stop short of it.
				const int32 RowRight = FMath::FloorToInt(RowGeometry.GetAbsolutePosition().X + RowGeometry.GetAbsoluteSize().X) - 4;
				int32 Left = INDEX_NONE;
				int32 Right = INDEX_NONE;
				InkSpan(LowerGeometry, LowerRight, RaiseLeft, Left, Right);
				if (Left != INDEX_NONE)
				{
					TestTrue(FString::Printf(TEXT("%s: %s's refund clears the down arrow (%d px)"), *Where, *Stem,
						Left - LowerRight), Left - LowerRight >= Gap);
					TestTrue(FString::Printf(TEXT("%s: %s's refund clears the up arrow (%d px)"), *Where, *Stem,
						RaiseLeft - Right), RaiseLeft - Right >= Gap);
					++Checked;
				}
				InkSpan(RaiseGeometry, RaiseRight, RowRight, Left, Right);
				if (Left != INDEX_NONE)
				{
					TestTrue(FString::Printf(TEXT("%s: %s's cost clears the up arrow (%d px)"), *Where, *Stem,
						Left - RaiseRight), Left - RaiseRight >= Gap);
					++Checked;
				}
			}
			TestEqual(FString::Printf(TEXT("%s: every credit number was measured"), *Where), Checked, 5);
		}
	}
	return true;
}

// #8355: training or untraining a skill moves its row to another section, and the list keeps its scroll offset:
// it neither jumps nor follows the row. On a small frame the list scrolls; scrolled partway, Axe is trained (its
// row moves up into Trained) and untrained again, and the offset is the same after each.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSkillScrollKeptTest,
	"Mattekar.UI.PreWorld.SkillResortKeepsScroll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSkillScrollKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldSkillsTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	ExpectNoPlayerFocus(*this);
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	AcUiPresentation::SetTextScaleOverride(1.5f);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
	if (Screen == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(*Domain->GetModel());
	Click(*Screen, PageButtons[2]);
	FFramePainter Painter(FIntPoint(1280, 720));
	Painter.Scale = 1.5f;
	TArray<FColor> Pixels;
	const auto PaintFrames = [&Painter, &Viewport, &Pixels, Screen]()
	{
		for (int32 Paint = 0; Paint < 10; ++Paint)
		{
			FAcPreWorldScreenTestAccess::Tick(*Screen);
			Pixels.Reset();
			Painter.Paint(Viewport, Pixels);
		}
	};
	PaintFrames();
	UScrollBox* List = Find<UScrollBox>(*Screen, TEXT("PreWorldRosterScroll"));
	if (!TestNotNull(TEXT("the list"), List) ||
		!TestTrue(FString::Printf(TEXT("the list scrolls on this frame (room %.1f)"), List->GetScrollOffsetOfEnd()),
			List->GetScrollOffsetOfEnd() > 8.0f))
	{
		return false;
	}
	// Partway down, short of the end, so a jump either way would show.
	const float Held = FMath::Max(1.0f, FMath::RoundToFloat(List->GetScrollOffsetOfEnd() * 0.5f));
	List->SetScrollOffset(Held);
	PaintFrames();
	TestEqual(TEXT("the list is scrolled partway"), List->GetScrollOffset(), Held, 0.5f);

	for (const TCHAR* Step : {TEXT("CreationSkill0Raise"), TEXT("CreationSkill0Lower")})
	{
		const FString Before = ChildNames(*Screen, TEXT("CreationSectionTrainedRows"));
		Click(*Screen, Step);
		PaintFrames();
		TestNotEqual(FString::Printf(TEXT("%s re-sorts the list"), Step),
			ChildNames(*Screen, TEXT("CreationSectionTrainedRows")), Before);
		TestEqual(FString::Printf(TEXT("%s keeps the scroll offset"), Step), List->GetScrollOffset(),
			FMath::Min(Held, List->GetScrollOffsetOfEnd()), 0.5f);
	}

	// The player's own scroll right after a step is not undone: the hold gives way to it.
	Click(*Screen, TEXT("CreationSkill0Raise"));
	List->SetScrollOffset(0.0f);
	List->OnUserScrolled.Broadcast(0.0f);
	PaintFrames();
	TestEqual(TEXT("a wheel or bar scroll after a step stays"), List->GetScrollOffset(), 0.0f, 0.5f);
	return true;
}

// #2192: the creator on a short frame. At 1920x1080 (UI Scale 1, Text Scale 1.0 and 1.5) it is as before: its
// title, the Skills page's detail box under the list, the 3D preview beside it, the name field over the list.
// On its worst case (1280x720, UI Scale 1.25, Text Scale 1.5) the title leaves the frame, and the Skills page
// puts the detail box beside the list in place of the preview and leaves the name field out; another page puts
// the name field, the preview and the detail box back (the title stays out on the short frame).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldSkillsDetailPlacementTest,
	"Mattekar.UI.PreWorld.SkillsDetailPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldSkillsDetailPlacementTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldScreenTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted placement checks are skipped"));
		return true;
	}
	const FOldScreens Old;
	FNoStaleScrollWarning NoStaleScroll(*this);
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	struct FCase
	{
		const TCHAR* Name;
		FIntPoint Pixels;
		float Scale;
		float TextScale;
		bool bBeside;
	};
	const FCase Cases[] = {
		{TEXT("1920x1080, Text Scale 1.0"), FIntPoint(1920, 1080), 1.0f, 1.0f, false},
		{TEXT("1920x1080, Text Scale 1.5"), FIntPoint(1920, 1080), 1.0f, 1.5f, false},
		{TEXT("1280x720 at UI Scale 1.25, Text Scale 1.5"), FIntPoint(1280, 720), 1.25f, 1.5f, true},
	};
	for (const FCase& Case : Cases)
	{
		AcUiPresentation::SetTextScaleOverride(Case.TextScale);
		FHudLayoutTestViewport Viewport;
		UAcPreWorldScreen* Screen = MakeScreen(*this, Viewport);
		if (Screen == nullptr)
		{
			return false;
		}
		ON_SCOPE_EXIT { Screen->RemoveFromParent(); };
		UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
		PublishRoster(*Domain->GetModel());
		Screen->SetPreWorldDomain(Domain);
		OpenCreation(*Domain->GetModel(), 10u);
		PublishSkillDefinitions(*Domain);
		FFramePainter Painter(Case.Pixels);
		Painter.Scale = Case.Scale;
		TArray<FColor> Pixels;
		const auto Settle = [&]()
		{
			for (int32 Paint = 0; Paint < 6; ++Paint)
			{
				Pixels.Reset();
				Painter.Paint(Viewport, Pixels);
			}
		};
		Settle();
		Click(*Screen, PageButtons[2]);
		Click(*Screen, TEXT("CreationSkill3"));
		Settle();
		const UWidget* Detail = Find<UWidget>(*Screen, TEXT("CreationSkillDetail"));
		const UWidget* Under = Find<UWidget>(*Screen, TEXT("CreationSkillDetailUnder"));
		const UWidget* Beside = Find<UWidget>(*Screen, TEXT("CreationSkillDetailBeside"));
		if (!TestTrue(FString::Printf(TEXT("%s: the detail box and its places are built"), Case.Name),
			Detail && Under && Beside))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("%s: the detail box shows"), Case.Name), IsShown(*Screen, TEXT("CreationSkillDetail")));
		TestEqual(FString::Printf(TEXT("%s: the detail box sits %s the list"), Case.Name,
			Case.bBeside ? TEXT("beside") : TEXT("under")), Detail->GetParent() == Beside, Case.bBeside);
		TestEqual(FString::Printf(TEXT("%s: the preview shows"), Case.Name), IsShown(*Screen, TEXT("PreWorldPreviewBlock")),
			!Case.bBeside);
		TestEqual(FString::Printf(TEXT("%s: the name field shows"), Case.Name), IsShown(*Screen, TEXT("CreationName")),
			!Case.bBeside);
		TestEqual(FString::Printf(TEXT("%s: the screen's title shows"), Case.Name), IsShown(*Screen, TEXT("PreWorldTitle")),
			!Case.bBeside);
		// Another page: the name field and the preview are back, and the detail box is put back under the list.
		Click(*Screen, PageButtons[3]);
		Settle();
		TestTrue(FString::Printf(TEXT("%s, Appearance: the name field shows"), Case.Name), IsShown(*Screen, TEXT("CreationName")));
		TestTrue(FString::Printf(TEXT("%s, Appearance: the preview shows"), Case.Name),
			IsShown(*Screen, TEXT("PreWorldPreviewBlock")));
		TestTrue(FString::Printf(TEXT("%s, Appearance: the detail box is back under the list, hidden"), Case.Name),
			Detail->GetParent() == Under && !IsShown(*Screen, TEXT("CreationSkillDetail")));
		TestEqual(FString::Printf(TEXT("%s, Appearance: the screen's title shows"), Case.Name),
			IsShown(*Screen, TEXT("PreWorldTitle")), !Case.bBeside);
	}
	return true;
}

// #9476: over the scene, a skill that can go neither down nor up is still reached, to read about it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldLockedSkillTest, "Mattekar.UI.PreWorld.LockedSkillIsReached",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldLockedSkillTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcPreWorldSkillsTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the skill list's keys are skipped"));
		return true;
	}
	FAcConsoleVariableOverride Switch;
	ON_SCOPE_EXIT { Switch.Restore(); };
	Switch.Apply(TEXT("ac.CharacterScreens"), TEXT("1"));
	ExpectNoPlayerFocus(*this);
	FHudLayoutTestViewport Viewport;
	UAcPreWorldScreen* Screen = CreateWidget<UAcPreWorldScreen>(Viewport.World, UAcPreWorldScreen::StaticClass());
	if (!TestNotNull(TEXT("the screen is created"), Screen))
	{
		return false;
	}
	FAcPreWorldScreenTestAccess::Initialize(*Screen);
	FAcUiSlateTestHost Host(Screen->TakeWidget(), FVector2D(1920.0, 1080.0));
	ON_SCOPE_EXIT { static_cast<UWidget*>(Screen)->ReleaseSlateResources(true); };
	UAcPreWorldDomain* Domain = FAcUiModelTestAccess::MakePreWorldDomain();
	PublishRoster(*Domain->GetModel());
	Screen->SetPreWorldDomain(Domain);
	PublishSkillDefinitions(*Domain);
	OpenCreation(*Domain->GetModel());
	Click(*Screen, PageButtons[2]);
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("Nothing is painted here: the moves by place are skipped"));
		return true;
	}
	FWidgetRenderer* Renderer = new FWidgetRenderer(true);
	ON_SCOPE_EXIT { BeginCleanup(Renderer); };
	TStrongObjectPtr<UTextureRenderTarget2D> Target(
		FWidgetRenderer::CreateTargetFor(FVector2D(1920.0, 1080.0), TF_Bilinear, true));
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		FAcPreWorldScreenTestAccess::Tick(*Screen);
		Host.Prepass();
		// The arrows go by where things are, which a paint works out.
		FHittestGrid Grid;
		Renderer->DrawWindow(Target.Get(), Grid, Host.Window, 1.0f, FVector2D(1920.0, 1080.0), 0.0f);
		FlushRenderingCommands();
	}

	UAcUiButton* BowRaise = Find<UAcUiButton>(*Screen, TEXT("CreationSkill1Raise"));
	if (!TestNotNull(TEXT("Bow's raise button"), BowRaise))
	{
		return false;
	}
	TestTrue(TEXT("Life Magic can go neither way"), !IsEnabled(*Screen, TEXT("CreationSkill3Lower")) &&
		!IsEnabled(*Screen, TEXT("CreationSkill3Raise")));
	BowRaise->SetKeyboardFocus();
	FAcUiSlateTestHost::PressKey(EKeys::Down, FModifierKeysState());
	TestEqual(TEXT("Down from Bow: Life Magic's row"), Screen->GetFocusedControlName(), FString(TEXT("CreationSkill3")));
	TestEqual(TEXT("and the detail is its"), TextOf(*Screen, TEXT("PreWorldCreateRightHeadingTitle")), FString(TEXT("Life Magic")));
	FAcUiSlateTestHost::PressKey(EKeys::Up, FModifierKeysState());
	TestTrue(FString::Printf(TEXT("Up goes back to Bow (%s)"), *Screen->GetFocusedControlName()),
		Screen->GetFocusedControlName().StartsWith(TEXT("CreationSkill1")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
