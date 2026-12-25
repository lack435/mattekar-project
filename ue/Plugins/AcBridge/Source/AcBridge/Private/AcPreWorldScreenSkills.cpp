// The character creator's Skills page (#2155): retail's skills page on the kit. Four collapsible sections
// (Specialized, Trained, Usable untrained, Unusable untrained, as the character sheet groups them), each
// skill a kit list row with its score and what lowering and raising it refunds and costs, and its own
// lower and raise buttons; a detail box under the list for the selected skill. UAcPreWorldScreen is
// declared once in the public header and implemented across several translation units.

#include "AcPreWorldScreen.h"

#include "AcCharacterCreateStage.h"
#include "AcCharacterDomain.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldCreationCredits.h"
#include "AcPreWorldCreationSkills.h"
#include "AcPreWorldCreationStep.h"
#include "AcPreWorldDomain.h"
#include "AcPreWorldModel.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiChevron.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitGlyphs.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiSection.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

using AcPreWorldCreationSkills::ESection;

/** A skill row's columns: the name, the score, then the lower button and its refund, the raise button and its cost. */
enum EAcPreWorldSkillColumn : int32
{
	SkillColumnName = 0,
	SkillColumnScore = 1,
	SkillColumnLowerButton = 2,
	SkillColumnLower = 3,
	SkillColumnRaiseButton = 4,
	SkillColumnRaise = 5,
	SkillColumnCount = 6,
};

/** Over the scene (#9476): a row's text, and its drawn arrows. */
static constexpr int32 CreateSkillTextSize = 16;
static constexpr float CreateSkillChevronHeight = 28.0f;

static TArray<FAcUiListColumn> PreWorldSkillColumns()
{
	TArray<FAcUiListColumn> Columns;
	Columns.SetNum(SkillColumnCount);
	Columns[SkillColumnName].FillWeight = 1.0f;
	Columns[SkillColumnScore].FixedWidth = 46.0f;
	Columns[SkillColumnScore].Align = HAlign_Right;
	Columns[SkillColumnScore].Kind = EAcUiCellKind::Number;
	// A button column holds no text, but it is a text column so it grows with Text Scale as its glyph does
	// (an icon column keeps its width, and the kit's label fit would shrink the glyph to it).
	for (const int32 Button : {SkillColumnLowerButton, SkillColumnRaiseButton})
	{
		Columns[Button].FixedWidth = 30.0f;
		Columns[Button].Align = HAlign_Center;
	}
	// A credit number sits centred in its column, clear of the button before it and the one after (review 18:
	// left-aligned, "the 2 ... is up against the - box").
	for (const int32 Cost : {SkillColumnLower, SkillColumnRaise})
	{
		Columns[Cost].FixedWidth = 44.0f;
		Columns[Cost].Align = HAlign_Center;
		Columns[Cost].bEllipsis = false;
	}
	return Columns;
}

/** The skills page's key for a skill's held button states (CreationSettledArrows), as a choice row's. */
static int32 PreWorldSkillHeldKey(int32 SkillId)
{
	return (static_cast<int32>(EAcPreWorldCreationField::Skill) << 16) | (SkillId & 0xFFFF);
}

static FText PreWorldSkillSectionTitle(int32 Section)
{
	switch (static_cast<ESection>(Section))
	{
	case ESection::Specialized: return NSLOCTEXT("MattekarPreWorld", "SkillsSpecialized", "Specialized");
	case ESection::Trained: return NSLOCTEXT("MattekarPreWorld", "SkillsTrained", "Trained");
	case ESection::UseableUntrained: return NSLOCTEXT("MattekarPreWorld", "SkillsUsableUntrained", "Usable Untrained");
	default: return NSLOCTEXT("MattekarPreWorld", "SkillsUnusableUntrained", "Unusable Untrained");
	}
}

static const TCHAR* PreWorldSkillSectionName(int32 Section)
{
	switch (static_cast<ESection>(Section))
	{
	case ESection::Specialized: return TEXT("CreationSectionSpecialized");
	case ESection::Trained: return TEXT("CreationSectionTrained");
	case ESection::UseableUntrained: return TEXT("CreationSectionUsableUntrained");
	default: return TEXT("CreationSectionUnusableUntrained");
	}
}

/** A formula attribute's name (the formula's selector: 1 Strength ... 6 Self), empty for none. */
static FText PreWorldSkillAttributeName(uint32 Selector)
{
	switch (Selector)
	{
	case 1: return NSLOCTEXT("MattekarPreWorld", "SkillStrength", "Strength");
	case 2: return NSLOCTEXT("MattekarPreWorld", "SkillEndurance", "Endurance");
	case 3: return NSLOCTEXT("MattekarPreWorld", "SkillQuickness", "Quickness");
	case 4: return NSLOCTEXT("MattekarPreWorld", "SkillCoordination", "Coordination");
	case 5: return NSLOCTEXT("MattekarPreWorld", "SkillFocus", "Focus");
	case 6: return NSLOCTEXT("MattekarPreWorld", "SkillSelf", "Self");
	default: return FText::GetEmpty();
	}
}

/** Retail's formula line: "(Focus + Self) / 4", "(2 x Coordination + Quickness) / 3", "Focus / 3". */
static FText PreWorldSkillFormula(const FAcCharacterCatalogEntry& Definition)
{
	TArray<FString> Terms;
	for (const TPair<uint32, uint32>& Term : {TPair<uint32, uint32>(Definition.FormulaX, Definition.Attribute1),
		TPair<uint32, uint32>(Definition.FormulaY, Definition.Attribute2)})
	{
		const FText Name = PreWorldSkillAttributeName(Term.Value);
		if (Term.Key == 0u || Name.IsEmpty())
		{
			continue;
		}
		Terms.Add(Term.Key == 1u ? Name.ToString() : FString::Printf(TEXT("%u x %s"), Term.Key, *Name.ToString()));
	}
	if (Definition.FormulaW != 0u)
	{
		Terms.Add(FString::FromInt(static_cast<int32>(Definition.FormulaW)));
	}
	if (Terms.IsEmpty() || Definition.FormulaDivisor == 0u)
	{
		return FText::GetEmpty();
	}
	FString Sum = FString::Join(Terms, TEXT(" + "));
	if (Definition.FormulaDivisor != 1u)
	{
		Sum = (Terms.Num() > 1 ? FString::Printf(TEXT("(%s)"), *Sum) : Sum) +
			FString::Printf(TEXT(" / %u"), Definition.FormulaDivisor);
	}
	return FText::FromString(Sum);
}

namespace
{
	/** One shown skill: what its row, buttons and the detail box read. */
	struct FPreWorldSkillLine
	{
		int32 SkillId = 0;
		FString Name;
		uint32 Level = 0u;
		ESection Section = ESection::Hidden;
		const FAcCharacterCatalogEntry* Definition = nullptr;
		/** The step down's refund and the step up's cost (UnavailableStepCost or more: it cannot go there). */
		int32 LowerRefund = 0;
		int32 RaiseCost = 0;
		/** Held at trained: training it is free (AcPreWorldCreationStep::SkillFloor). */
		bool bLocked = false;
		/** The heritage's own entry is what makes it free (Arcane Lore), not the skill's base cost (Run). */
		bool bHeritageTrains = false;
	};
}

/** The skills the presented draft offers, in their sections and by name. */
static TArray<FPreWorldSkillLine> GatherPreWorldSkills(const UAcPreWorldDomain& Domain)
{
	TArray<FPreWorldSkillLine> Lines;
	const UAcPreWorldModel* Model = Domain.GetModel();
	if (!Model || !Model->HasCreationCatalog() || !Model->HasCreationState())
	{
		return Lines;
	}
	const FAcPreWorldCreationCatalogState& Catalog = Model->GetCreationCatalog();
	const AcPreWorldCreationProposal& Draft = Domain.GetPresentedCreation();
	const uint32 Count = FMath::Min<uint32>(Draft.skill_count, AC_PREWORLD_CREATION_MAX_SKILLS);
	for (const FAcPreWorldCreationOptionState& Option : Catalog.Options)
	{
		if (Option.Kind != AC_PREWORLD_CREATION_OPTION_SKILL ||
			(Option.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u || Option.NativeIndex >= Count ||
			Lines.ContainsByPredicate([&Option](const FPreWorldSkillLine& Line)
			{
				return Line.SkillId == static_cast<int32>(Option.NativeIndex);
			}))
		{
			continue;
		}
		FPreWorldSkillLine Line;
		Line.SkillId = static_cast<int32>(Option.NativeIndex);
		Line.Level = FMath::Min<uint32>(Draft.skill_levels[Option.NativeIndex], 3u);
		Line.Definition = Domain.FindSkillDefinition(Option.NativeIndex);
		Line.Name = !Option.Label.IsEmpty() ? Option.Label
			: Line.Definition ? Line.Definition->Name : FString::Printf(TEXT("Skill %u"), Option.NativeIndex);
		Line.Section = AcPreWorldCreationSkills::SkillSection(Line.Level,
			Line.Definition ? Line.Definition->MinimumLevel : 0u);
		if (Line.Section == ESection::Hidden)
		{
			continue;
		}
		const AcPreWorldCreationCredits::FSkillCosts Costs =
			AcPreWorldCreationCredits::SkillCosts(Catalog, Draft.heritage_key, Option.NativeIndex);
		const uint32 Floor = AcPreWorldCreationStep::SkillFloor(Catalog, Draft.heritage_key, Option.NativeIndex);
		Line.bLocked = Floor >= 2u && Line.Level == Floor;
		Line.bHeritageTrains = Line.bLocked && Catalog.Options.ContainsByPredicate(
			[&Option, &Draft](const FAcPreWorldCreationOptionState& Entry)
			{
				return Entry.Kind == AC_PREWORLD_CREATION_OPTION_SKILL && Entry.NativeIndex == Option.NativeIndex &&
					Entry.HeritageKey == Draft.heritage_key &&
					(Entry.Flags & AC_PREWORLD_CREATION_OPTION_FLAG_HERITAGE_DEFAULT) != 0u;
			});
		Line.LowerRefund = Line.Level > Floor
			? -AcPreWorldCreationCredits::SkillStepCost(Costs, Line.Level, Line.Level - 1u) : 0;
		Line.RaiseCost = Line.Level < 3u ? AcPreWorldCreationCredits::SkillStepCost(Costs, Line.Level, Line.Level + 1u)
			: 0;
		Lines.Add(MoveTemp(Line));
	}
	Lines.Sort([](const FPreWorldSkillLine& Left, const FPreWorldSkillLine& Right)
	{
		if (Left.Section != Right.Section)
		{
			return Left.Section < Right.Section;
		}
		const int32 ByName = Left.Name.Compare(Right.Name, ESearchCase::IgnoreCase);
		return ByName != 0 ? ByName < 0 : Left.SkillId < Right.SkillId;
	});
	return Lines;
}

/** Why a raise is off, from the draft alone; empty when it is simply as high as it goes. */
static FText PreWorldSkillRaiseReason(const FPreWorldSkillLine& Line, int32 Remaining)
{
	if (Line.Level >= 3u)
	{
		return FText::GetEmpty();
	}
	if (Line.RaiseCost >= AcPreWorldCreationCredits::UnavailableStepCost)
	{
		return Line.Level == 1u
			? NSLOCTEXT("MattekarPreWorld", "SkillCannotTrain", "This skill can't be trained.")
			: NSLOCTEXT("MattekarPreWorld", "SkillCannotSpecialize", "This skill can't be specialized.");
	}
	return Line.RaiseCost > Remaining
		? NSLOCTEXT("MattekarPreWorld", "SkillNotEnoughCredits", "Not enough credits.") : FText::GetEmpty();
}

void UAcPreWorldScreen::BuildCreationSkillDetail(UVerticalBox* ControlsColumn)
{
	if (!ControlsColumn || !WidgetTree)
	{
		return;
	}
	CreationSkillDetail = AcTextStyle::MakePanel(WidgetTree, TEXT("CreationSkillDetail"), AcTextStyle::Panel(),
		FMargin(12.0f, 8.0f));
	UVerticalBox* Lines = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		TEXT("CreationSkillDetailLines"));
	// The box takes under a third of the column below the list (a fill share), and a long description scrolls
	// inside it: the list keeps its room on a small screen at a large Text Scale.
	CreationSkillDetailScroll = WidgetTree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(),
		TEXT("CreationSkillDetailScroll"));
	CreationSkillDetailScroll->AddChild(Lines);
	CreationSkillDetail->SetContent(CreationSkillDetailScroll);
	CreationSkillDetailTitle = AcTextStyle::MakeText(WidgetTree, TEXT("CreationSkillDetailTitle"), FText(),
		AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Shell);
	CreationSkillDetailText = AcTextStyle::MakeText(WidgetTree, TEXT("CreationSkillDetailText"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell);
	CreationSkillDetailText->SetAutoWrapText(true);
	CreationSkillDetailReason = AcTextStyle::MakeText(WidgetTree, TEXT("CreationSkillDetailReason"), FText(),
		AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell);
	CreationSkillDetailReason->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(CreationSkillDetailReason, AcTextStyle::EAcPaletteRole::Warning);
	Lines->AddChildToVerticalBox(CreationSkillDetailTitle)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	Lines->AddChildToVerticalBox(CreationSkillDetailText);
	Lines->AddChildToVerticalBox(CreationSkillDetailReason)->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	CreationSkillDetail->SetVisibility(ESlateVisibility::Collapsed);
	// It sits in one of two places (UpdateCreatorCompactLayout): under the list, or beside it in the context
	// column on a short screen (#2192). Each place is a holder whose slot keeps its share; an empty or hidden
	// one is collapsed, so it takes no room.
	CreationSkillDetailUnder = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
		TEXT("CreationSkillDetailUnder"));
	CreationSkillDetailUnder->SetVisibility(ESlateVisibility::Collapsed);
	CreationSkillDetailUnder->SetContent(CreationSkillDetail);
	if (UVerticalBoxSlot* DetailSlot = ControlsColumn->AddChildToVerticalBox(CreationSkillDetailUnder))
	{
		DetailSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 14.0f));
		FSlateChildSize Share(ESlateSizeRule::Fill);
		Share.Value = 0.4f;
		DetailSlot->SetSize(Share);
	}
	CreationSkillDetailBeside = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
		TEXT("CreationSkillDetailBeside"));
	CreationSkillDetailBeside->SetVisibility(ESlateVisibility::Collapsed);
	if (CreationPreviewColumn)
	{
		if (UVerticalBoxSlot* BesideSlot = CreationPreviewColumn->AddChildToVerticalBox(CreationSkillDetailBeside))
		{
			BesideSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
	}
}

void UAcPreWorldScreen::ShowCreationSkillDetail(bool bShow)
{
	bCreationSkillDetailShown = bShow;
	if (CreationSkillDetail)
	{
		CreationSkillDetail->SetVisibility(bShow ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	}
	UpdateCreatorCompactLayout();
}

bool UAcPreWorldScreen::IsCreatorCompact() const
{
	if (CreateStage || !Domain || !Domain->GetModel() ||
		Domain->GetModel()->GetMode() != EAcPreWorldPresentationMode::Creating || LastResponsiveAppliedSize.Y <= 1.0 || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	// The frame's height (what the screen gives it, whatever it holds, so the choice never feeds back on
	// itself) in lines of the shell's body text, so Text Scale counts as a smaller screen does.
	const float LineHeight = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->GetMaxCharacterHeight(
		AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Shell));
	return LineHeight > 0.0f && LastResponsiveAppliedSize.Y < LineHeight * CompactCreatorFrameLines;
}

bool UAcPreWorldScreen::UpdateCreatorCompactLayout()
{
	// Over the scene everything has its place at every size (UAcCharacterCreateStage::Fit).
	if (CreateStage || !CreationSkillDetail || !CreationSkillDetailUnder || !CreationSkillDetailBeside || !Domain ||
		!Domain->GetModel())
	{
		return false;
	}
	// #2192: on a short frame the creator gives its controls column the room: its screen title and rule
	// leave (the page tabs name the page, the status line under them says what to do), and on the Skills
	// page the detail box goes beside the list, in the context column (the 3D preview gives way there), and
	// the name field leaves the page (the summary line over the detail box still shows the name).
	const bool bCompact = IsCreatorCompact();
	const bool bCompactSkills = bCompact && CreationPage == 2;
	const bool bFrameChanged = bCompact != bCompactCreatorFrame;
	const bool bSkillsChanged = bCompactSkills != bCompactCreatorSkills;
	bCompactCreatorFrame = bCompact;
	bCompactCreatorSkills = bCompactSkills;
	if (bFrameChanged)
	{
		const ESlateVisibility Title = bCompact || IsWaitingState(Domain->GetModel())
			? ESlateVisibility::Collapsed : ESlateVisibility::Visible;
		for (UWidget* Widget : {static_cast<UWidget*>(TitleText), static_cast<UWidget*>(TitleRule)})
		{
			if (Widget)
			{
				Widget->SetVisibility(Title);
			}
		}
	}
	USizeBox* Holder = bCompactSkills ? CreationSkillDetailBeside.Get() : CreationSkillDetailUnder.Get();
	if (CreationSkillDetail->GetParent() != Holder)
	{
		Holder->SetContent(CreationSkillDetail);
	}
	const auto Show = [](USizeBox& Each, bool bShow)
	{
		const ESlateVisibility Wanted = bShow ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
		if (Each.GetVisibility() != Wanted)
		{
			Each.SetVisibility(Wanted);
		}
	};
	Show(*CreationSkillDetailUnder, bCreationSkillDetailShown && !bCompactSkills);
	Show(*CreationSkillDetailBeside, bCreationSkillDetailShown && bCompactSkills);
	if (bSkillsChanged && NameBox && Domain->GetModel()->GetMode() == EAcPreWorldPresentationMode::Creating)
	{
		NameBox->SetVisibility(bCompactSkills ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	}
	return bFrameChanged || bSkillsChanged;
}

UAcUiSection* UAcPreWorldScreen::FindOrAddCreationSkillSection(int32 Section)
{
	if (CreationSkillSections.Num() <= Section)
	{
		CreationSkillSections.SetNum(Section + 1);
	}
	if (UAcUiSection* Existing = CreationSkillSections[Section])
	{
		return Existing;
	}
	UAcUiSection* Created = WidgetTree->ConstructWidget<UAcUiSection>(UAcUiSection::StaticClass(),
		FName(PreWorldSkillSectionName(Section)));
	UVerticalBox* Rows = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		FName(FString(PreWorldSkillSectionName(Section)) + TEXT("Rows")));
	Created->AddChild(Rows);
	FAcUiPayload Payload;
	Payload.Key = FName(PreWorldSkillSectionName(Section));
	Payload.Id = Section;
	Created->SetPayload(Payload);
	Created->SetTitle(PreWorldSkillSectionTitle(Section));
	Created->OnSectionExpansionChanged().AddUObject(this, &UAcPreWorldScreen::HandleCreationSkillSectionChanged);
	CreationSkillSections[Section] = Created;
	return Created;
}

UAcUiListRow* UAcPreWorldScreen::FindOrAddCreationSkillRow(int32 SkillId)
{
	if (UAcUiListRow* Existing = CreationSkillRows.FindRef(SkillId))
	{
		return Existing;
	}
	// The row (CreationSkill<id>, which a click selects) under its two buttons, laid out in the row's own
	// columns: the buttons sit on the row's plate, and a press anywhere else on it is the row's.
	const FString Stem = FString::Printf(TEXT("CreationSkill%d"), SkillId);
	UOverlay* Box = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), FName(Stem + TEXT("Row")));
	UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(), FName(Stem));
	Row->SetColumns(PreWorldSkillColumns());
	if (CreateStage)
	{
		Row->SetFlat(true);
		Row->SetTextSize(CreateSkillTextSize);
		// For a skill with neither button on: the keyboard still reaches it, to read about it.
		Row->SetShellFocusable(true);
	}
	Row->SetCellTone(SkillColumnLower, EAcUiTone::Muted);
	FAcUiPayload Payload;
	Payload.Key = TEXT("CreationSkill");
	Payload.Id = SkillId;
	Row->SetPayload(Payload);
	Row->OnPayloadClicked().AddUObject(this, &UAcPreWorldScreen::HandleCreationSkillRowClicked);
	if (UOverlaySlot* RowSlot = Box->AddChildToOverlay(Row))
	{
		RowSlot->SetHorizontalAlignment(HAlign_Fill);
		RowSlot->SetVerticalAlignment(VAlign_Fill);
	}
	UHorizontalBox* Buttons = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		FName(Stem + TEXT("Buttons")));
	Buttons->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	if (UOverlaySlot* ButtonsSlot = Box->AddChildToOverlay(Buttons))
	{
		ButtonsSlot->SetHorizontalAlignment(HAlign_Fill);
		ButtonsSlot->SetVerticalAlignment(VAlign_Center);
	}
	const auto MakeButton = [this, &Stem, SkillId](const TCHAR* Suffix, int32 Direction,
		const FText& AccessibleLabel)
	{
		UAcUiButton* Button = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(),
			FName(Stem + Suffix));
		Button->SetShellFocusable(true);
		Button->SetRole(EAcUiButtonRole::Compact);
		if (CreateStage)
		{
			UAcUiChevron* Chevron = WidgetTree->ConstructWidget<UAcUiChevron>(UAcUiChevron::StaticClass(),
				FName(Stem + Suffix + TEXT("Chevron")));
			Chevron->Configure(true, CreateSkillChevronHeight);
			Chevron->SetMarksUsable(true);
			Chevron->SetRenderTransformAngle(Direction < 0 ? 90.0f : -90.0f);
			Button->SetRole(EAcUiButtonRole::Icon);
			Button->SetContent(Chevron);
		}
		// Down and up arrows, not the stepper's "-" and "+" (review 18: a skill steps down and up a level).
		else if (Direction < 0)
		{
			AcUiKitGlyphs::SetStepDown(*Button);
		}
		else
		{
			AcUiKitGlyphs::SetStepUp(*Button);
		}
		// Named for its skill once the row binds ("Train Axe"); a glyph button always needs one.
		Button->SetAccessibleLabel(AccessibleLabel);
		FAcUiPayload ButtonPayload;
		ButtonPayload.Key = TEXT("CreationSkill");
		ButtonPayload.Id = SkillId;
		ButtonPayload.Aux = Direction;
		Button->SetPayload(ButtonPayload);
		Button->OnPayloadClicked().AddUObject(this, &UAcPreWorldScreen::HandleCreationSkillButtonClicked);
		return Button;
	};
	UAcUiButton* Lower = MakeButton(TEXT("Lower"), -1,
		NSLOCTEXT("MattekarPreWorld", "SkillLowerButton", "Lower This Skill"));
	UAcUiButton* Raise = MakeButton(TEXT("Raise"), 1,
		NSLOCTEXT("MattekarPreWorld", "SkillRaiseButton", "Raise This Skill"));
	CreationSkillRows.Add(SkillId, Row);
	CreationSkillRowBoxes.Add(SkillId, Box);
	CreationSkillButtonRows.Add(SkillId, Buttons);
	CreationSkillLowerButtons.Add(SkillId, Lower);
	CreationSkillRaiseButtons.Add(SkillId, Raise);
	// Each column a box: the buttons' centred in theirs, the rest empty and passing the pointer to the row.
	for (int32 Column = 0; Column < SkillColumnCount; ++Column)
	{
		USizeBox* Cell = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			FName(FString::Printf(TEXT("%sCell%d"), *Stem, Column)));
		UAcUiButton* Content = Column == SkillColumnLowerButton ? Lower : Column == SkillColumnRaiseButton ? Raise
			: nullptr;
		Cell->SetVisibility(Content ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::HitTestInvisible);
		if (Content)
		{
			Cell->SetContent(Content);
			if (USizeBoxSlot* ContentSlot = Cast<USizeBoxSlot>(Content->Slot))
			{
				// Over the scene there is no box to aim at, so the whole cell takes the click.
				ContentSlot->SetHorizontalAlignment(CreateStage ? HAlign_Fill : HAlign_Center);
				ContentSlot->SetVerticalAlignment(CreateStage ? VAlign_Fill : VAlign_Center);
			}
		}
		Buttons->AddChildToHorizontalBox(Cell);
	}
	return Row;
}

void UAcPreWorldScreen::ClearCreationSkills()
{
	if (CreationSkillLaidOut.IsEmpty() && !CreationSkillHeader)
	{
		return;
	}
	if (CreationStepsBox && CreationSkillHeader && CreationSkillHeader->GetParent() == CreationStepsBox)
	{
		CreationStepsBox->ClearChildren();
	}
	CreationSkillLaidOut.Reset();
	CreationSkillOrder.Reset();
	ShowCreationSkillDetail(false);
	CreationSkillHeldScrollFrames = 0;
}

void UAcPreWorldScreen::LayoutCreationSkills()
{
	RequestLayoutSettle();
	if (!CreationStepsBox || !WidgetTree)
	{
		return;
	}
	// The focused button is taken out with its row: it gets the keyboard back once the row is back.
	int32 FocusedDirection = 0;
	const int32 FocusedSkill = FindFocusedCreationSkill(FocusedDirection);
	// A skill the player moves (it is selected, or its button holds the keyboard) into a collapsed section
	// opens that section, so the row stays in sight and in the keyboard's reach.
	for (const TPair<int32, int32>& Entry : CreationSkillOrder)
	{
		const TPair<int32, int32>* Before = CreationSkillLaidOut.FindByPredicate([&Entry](const TPair<int32, int32>& Old)
		{
			return Old.Key == Entry.Key;
		});
		if ((Entry.Key == SelectedCreationSkill || Entry.Key == FocusedSkill) && Before && Before->Value != Entry.Value)
		{
			CollapsedCreationSkillSections.Remove(Entry.Value);
		}
	}
	if (!CreationSkillHeader)
	{
		TArray<FText> Labels;
		Labels.SetNum(SkillColumnCount);
		Labels[SkillColumnName] = NSLOCTEXT("MattekarPreWorld", "SkillsHeaderSkill", "Skill");
		Labels[SkillColumnScore] = NSLOCTEXT("MattekarPreWorld", "SkillsHeaderScore", "Score");
		Labels[SkillColumnLower] = NSLOCTEXT("MattekarPreWorld", "SkillsHeaderLower", "Lower");
		Labels[SkillColumnRaise] = NSLOCTEXT("MattekarPreWorld", "SkillsHeaderRaise", "Raise");
		CreationSkillHeader = UAcUiListRow::MakeHeader(*WidgetTree, TEXT("CreationSkillHeader"), PreWorldSkillColumns(),
			Labels);
	}
	for (const TObjectPtr<UAcUiSection>& Section : CreationSkillSections)
	{
		if (UPanelWidget* Rows = Section ? Cast<UPanelWidget>(Section->GetContent()) : nullptr)
		{
			Rows->ClearChildren();
		}
	}
	CreationStepsBox->ClearChildren();
	CreationStepsBox->AddChildToVerticalBox(CreationSkillHeader);
	TArray<int32> Counts;
	Counts.Init(0, static_cast<int32>(ESection::Hidden));
	for (const TPair<int32, int32>& Entry : CreationSkillOrder)
	{
		++Counts[Entry.Value];
	}
	for (int32 Section = 0; Section < static_cast<int32>(ESection::Hidden); ++Section)
	{
		UAcUiSection* Shown = FindOrAddCreationSkillSection(Section);
		Shown->SetCount(Counts[Section]);
		Shown->SetExpanded(!CollapsedCreationSkillSections.Contains(Section));
		CreationStepsBox->AddChildToVerticalBox(Shown)->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 2.0f));
		UVerticalBox* Rows = Cast<UVerticalBox>(Shown->GetContent());
		for (const TPair<int32, int32>& Entry : CreationSkillOrder)
		{
			if (Entry.Value != Section || !Rows)
			{
				continue;
			}
			FindOrAddCreationSkillRow(Entry.Key);
			if (UWidget* Box = CreationSkillRowBoxes.FindRef(Entry.Key))
			{
				Rows->AddChildToVerticalBox(Box)->SetPadding(FMargin(0.0f, 1.0f));
			}
		}
	}
	CreationSkillLaidOut = CreationSkillOrder;
	CreationSkillTextScale = -1.0f;
	if (FocusedSkill != INDEX_NONE)
	{
		UAcUiButton* Same = (FocusedDirection < 0 ? CreationSkillLowerButtons : CreationSkillRaiseButtons).FindRef(FocusedSkill);
		UAcUiButton* Sibling = (FocusedDirection < 0 ? CreationSkillRaiseButtons : CreationSkillLowerButtons).FindRef(FocusedSkill);
		if (UAcUiButton* Target = Same && Same->GetIsEnabled() ? Same : Sibling && Sibling->GetIsEnabled() ? Sibling : nullptr)
		{
			FocusControl(Target);
		}
		else if (CreateStage)
		{
			FocusControl(CreationSkillRows.FindRef(FocusedSkill));
		}
	}
}

void UAcPreWorldScreen::RebuildCreationSkills()
{
	if (!Domain || !CreationStepsBox || !WidgetTree)
	{
		return;
	}
	const TArray<FPreWorldSkillLine> Lines = GatherPreWorldSkills(*Domain);
	CreationSkillOrder.Reset();
	for (const FPreWorldSkillLine& Line : Lines)
	{
		CreationSkillOrder.Emplace(Line.SkillId, static_cast<int32>(Line.Section));
	}
	if (SelectedCreationSkill != INDEX_NONE &&
		!CreationSkillOrder.ContainsByPredicate([this](const TPair<int32, int32>& Entry)
		{
			return Entry.Key == SelectedCreationSkill;
		}))
	{
		SelectedCreationSkill = INDEX_NONE;
	}
	// A skill moving to another section takes its row out and puts it back: never inside the click that
	// moved it (#1928), so that waits for the next tick; the rows rebind in place now. The kept request
	// rebuilds whatever page shows by then, so a page change meanwhile wins.
	if (CreationSkillOrder != CreationSkillLaidOut &&
		!CreationSkillLayoutRebuild.DeferWhileRoutingInput(*this, [this]() { RebuildCreationControls(); }))
	{
		LayoutCreationSkills();
	}
	CreationStepsBox->SetVisibility(ESlateVisibility::Visible);
	ShowCreationSkillDetail(true);

	const int32 Remaining = Domain->GetPresentedRemainingSkillCredits();
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	// While a heritage, gender or profession edit settles, the buttons keep their last settled states (review 16).
	const bool bHold = Domain->IsCreationIdentityPending();
	const float TextScale = AcUiPresentation::GetTextScale();
	const bool bArrange = !FMath::IsNearlyEqual(TextScale, CreationSkillTextScale);
	CreationSkillTextScale = TextScale;
	const TArray<FAcUiListColumn> Columns = PreWorldSkillColumns();
	const FText Unavailable = FText::FromString(TEXT("--"));
	for (const FPreWorldSkillLine& Line : Lines)
	{
		UAcUiListRow* Row = FindOrAddCreationSkillRow(Line.SkillId);
		UAcUiButton* Lower = CreationSkillLowerButtons.FindRef(Line.SkillId);
		UAcUiButton* Raise = CreationSkillRaiseButtons.FindRef(Line.SkillId);
		if (bArrange)
		{
			if (UHorizontalBox* Buttons = CreationSkillButtonRows.FindRef(Line.SkillId))
			{
				TArray<UWidget*> Cells;
				for (UWidget* Cell : Buttons->GetAllChildren())
				{
					Cells.Add(Cell);
				}
				UAcUiListRow::ArrangePlainRow(*Buttons, Columns, Cells);
			}
		}
		const bool bRaiseUnavailable = Line.Level < 3u && Line.RaiseCost >= AcPreWorldCreationCredits::UnavailableStepCost;
		Row->SetCells({FText::FromString(Line.Name),
			Line.Definition ? FText::AsNumber(AcPreWorldCreationSkills::SkillScore(Line.Definition, Draft,
				static_cast<uint32>(Line.SkillId))) : FText::GetEmpty(),
			FText::GetEmpty(),
			Line.Level == 1u ? FText::GetEmpty() : Line.bLocked ? Unavailable : FText::AsNumber(Line.LowerRefund),
			FText::GetEmpty(),
			Line.Level >= 3u ? FText::GetEmpty() : bRaiseUnavailable ? Unavailable : FText::AsNumber(Line.RaiseCost)});
		Row->SetCellTone(SkillColumnRaise, bRaiseUnavailable || Line.RaiseCost > Remaining ? EAcUiTone::Muted
			: EAcUiTone::Normal);
		Row->SetUnavailable(Line.Section == ESection::UnuseableUntrained);
		Row->SetSelected(Line.SkillId == SelectedCreationSkill);
		const int32 Key = PreWorldSkillHeldKey(Line.SkillId);
		const TPair<bool, bool>* Held = bHold ? CreationSettledArrows.Find(Key) : nullptr;
		const TPair<bool, bool> States = Held ? *Held
			: TPair<bool, bool>(Domain->CanStepCreation(EAcPreWorldCreationField::Skill, Line.SkillId, -1),
				Domain->CanStepCreation(EAcPreWorldCreationField::Skill, Line.SkillId, 1));
		if (!bHold)
		{
			CreationSettledArrows.Add(Key, States);
		}
		const FText Name = FText::FromString(Line.Name);
		for (const TPair<UAcUiButton*, bool>& Button : {TPair<UAcUiButton*, bool>(Lower, States.Key),
			TPair<UAcUiButton*, bool>(Raise, States.Value)})
		{
			if (!Button.Key)
			{
				continue;
			}
			Button.Key->SetIsEnabled(Button.Value);
			// An off button lets the pointer through to its row, so a click on it still selects the skill.
			// Over the scene a step that does not exist has no arrow at all.
			const bool bExists = !CreateStage || (Button.Key == Lower ? Line.Level > 1u && !Line.bLocked
				: Line.Level < 3u && !bRaiseUnavailable);
			Button.Key->SetVisibility(Button.Value ? ESlateVisibility::Visible
				: bExists ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
		}
		// Each button says what it does: "Train Axe", "Unspecialize Axe" (also its tooltip).
		if (Lower)
		{
			Lower->SetAccessibleLabel(FText::Format(Line.Level >= 3u
				? NSLOCTEXT("MattekarPreWorld", "SkillUnspecialize", "Unspecialize {0}")
				: NSLOCTEXT("MattekarPreWorld", "SkillUntrain", "Untrain {0}"), Name));
		}
		if (Raise)
		{
			Raise->SetAccessibleLabel(FText::Format(Line.Level >= 2u
				? NSLOCTEXT("MattekarPreWorld", "SkillSpecialize", "Specialize {0}")
				: NSLOCTEXT("MattekarPreWorld", "SkillTrain", "Train {0}"), Name));
		}
	}
	RefreshCreationSkillDetail();
}

void UAcPreWorldScreen::RefreshCreationSkillDetail()
{
	RequestLayoutSettle();
	if (!CreationSkillDetailTitle || !CreationSkillDetailText || !CreationSkillDetailReason || !Domain)
	{
		return;
	}
	const TArray<FPreWorldSkillLine> Lines = GatherPreWorldSkills(*Domain);
	const FPreWorldSkillLine* Line = Lines.FindByPredicate([this](const FPreWorldSkillLine& Candidate)
	{
		return Candidate.SkillId == SelectedCreationSkill;
	});
	if (!Line)
	{
		CreationSkillDetailTitle->SetText(NSLOCTEXT("MattekarPreWorld", "SkillDetailNone", "Skills"));
		CreationSkillDetailText->SetText(NSLOCTEXT("MattekarPreWorld", "SkillDetailHint",
			"Select a skill to see what it does. Each costs a different number of credits to train or specialize."));
		CreationSkillDetailReason->SetVisibility(ESlateVisibility::Collapsed);
		return;
	}
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	TArray<FText> Body;
	if (Line->Definition)
	{
		Body.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "SkillDetailScore", "Score {0}"),
			FText::AsNumber(AcPreWorldCreationSkills::SkillScore(Line->Definition, Draft,
				static_cast<uint32>(Line->SkillId)))));
	}
	// Retail's info box: the score, the description, the level's bonus, then the formula.
	if (Line->Definition && !Line->Definition->Description.IsEmpty())
	{
		Body.Add(FText::FromString(Line->Definition->Description));
	}
	if (Line->Level == 2u)
	{
		Body.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "SkillTrainingBonus", "Training bonus +{0}"),
			FText::AsNumber(AcPreWorldCreationSkills::TrainedBonus)));
	}
	else if (Line->Level == 3u)
	{
		Body.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "SkillSpecializationBonus", "Specialization bonus +{0}"),
			FText::AsNumber(AcPreWorldCreationSkills::SpecializedBonus)));
	}
	else if (Line->Section == ESection::UnuseableUntrained)
	{
		Body.Add(NSLOCTEXT("MattekarPreWorld", "SkillUnusableUntrained", "You can't use this skill until it is trained."));
	}
	if (Line->Definition)
	{
		const FText Formula = PreWorldSkillFormula(*Line->Definition);
		if (!Formula.IsEmpty())
		{
			Body.Add(FText::Format(NSLOCTEXT("MattekarPreWorld", "SkillFormula", "Formula: {0}"), Formula));
		}
	}
	CreationSkillDetailTitle->SetText(FText::FromString(Line->Name));
	const FText Words = FText::Join(FText::FromString(TEXT("\n")), Body);
	CreationSkillDetailText->SetText(CreateStage ? FText::FromString(AcCharacterScreenStyle::TidyWords(Words.ToString())) : Words);
	// Why a button is off: the credits, a skill that can't go higher, or the heritage's training.
	TArray<FText> Reasons;
	const UAcUiButton* Raise = CreationSkillRaiseButtons.FindRef(Line->SkillId);
	const UAcUiButton* Lower = CreationSkillLowerButtons.FindRef(Line->SkillId);
	if (Raise && !Raise->GetIsEnabled())
	{
		const FText Reason = PreWorldSkillRaiseReason(*Line, Domain->GetPresentedRemainingSkillCredits());
		if (!Reason.IsEmpty())
		{
			Reasons.Add(Reason);
		}
	}
	if (Lower && !Lower->GetIsEnabled() && Line->bLocked)
	{
		Reasons.Add(Line->bHeritageTrains
			? NSLOCTEXT("MattekarPreWorld", "SkillHeritageTrains", "Your heritage trains this skill.")
			: NSLOCTEXT("MattekarPreWorld", "SkillFreeTraining", "Training this skill is free, so it stays trained."));
	}
	CreationSkillDetailReason->SetText(FText::Join(FText::FromString(TEXT(" ")), Reasons));
	CreationSkillDetailReason->SetVisibility(Reasons.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
}

void UAcPreWorldScreen::SelectCreationSkill(int32 SkillId)
{
	if (SelectedCreationSkill == SkillId)
	{
		return;
	}
	SelectedCreationSkill = SkillId;
	for (const TPair<int32, TObjectPtr<UAcUiListRow>>& Entry : CreationSkillRows)
	{
		if (Entry.Value)
		{
			Entry.Value->SetSelected(Entry.Key == SkillId);
		}
	}
	RefreshCreationSkillDetail();
}

void UAcPreWorldScreen::HandleCreationSkillRowClicked(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	(void)Row;
	SelectCreationSkill(static_cast<int32>(Payload.Id));
}

void UAcPreWorldScreen::HandleCreationSkillButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	const int32 SkillId = static_cast<int32>(Payload.Id);
	SelectCreationSkill(SkillId);
	// The row may move to another section: the list keeps its scroll offset meanwhile (HoldCreationSkillScroll).
	if (RosterScroll)
	{
		CreationSkillHeldScroll = RosterScroll->GetScrollOffset();
		CreationSkillHeldScrollFrames = 8;
	}
	(void)Button;
	AdjustCreationField(EAcPreWorldCreationField::Skill, SkillId, Payload.Aux < 0 ? -1 : 1);
}

void UAcPreWorldScreen::HandleCreationSkillSectionChanged(UAcUiSection& Section, bool bExpanded,
	const FAcUiPayload& Payload)
{
	(void)Section;
	if (bExpanded)
	{
		CollapsedCreationSkillSections.Remove(static_cast<int32>(Payload.Id));
	}
	else
	{
		CollapsedCreationSkillSections.Add(static_cast<int32>(Payload.Id));
	}
}

int32 UAcPreWorldScreen::FindFocusedCreationSkill(int32& OutDirection) const
{
	OutDirection = 0;
	for (const TPair<int32, int32>& Entry : CreationSkillLaidOut)
	{
		if (const UAcUiButton* Lower = CreationSkillLowerButtons.FindRef(Entry.Key); Lower && Lower->HasKeyboardFocus())
		{
			OutDirection = -1;
			return Entry.Key;
		}
		if (const UAcUiButton* Raise = CreationSkillRaiseButtons.FindRef(Entry.Key); Raise && Raise->HasKeyboardFocus())
		{
			OutDirection = 1;
			return Entry.Key;
		}
		if (const UAcUiListRow* Row = CreationSkillRows.FindRef(Entry.Key); Row && Row->HasKeyboardFocus())
		{
			return Entry.Key;
		}
	}
	return INDEX_NONE;
}

void UAcPreWorldScreen::HandleRosterUserScrolled(float CurrentOffset)
{
	(void)CurrentOffset;
	CreationSkillHeldScrollFrames = 0;
}

void UAcPreWorldScreen::HoldCreationSkillScroll()
{
	if (CreationSkillHeldScrollFrames <= 0)
	{
		return;
	}
	--CreationSkillHeldScrollFrames;
	if (!RosterScroll)
	{
		CreationSkillHeldScrollFrames = 0;
		return;
	}
	// The re-sorted rows lay out over the next frames, and the list may be shorter now: the offset is put back each
	// frame until then, as far as the list's end allows. The view stays put and the row goes to its new section
	// out of the way, as the player asked (#8355); it used to follow the row, and jumped when that missed.
	const float Held = FMath::Min(CreationSkillHeldScroll, RosterScroll->GetScrollOffsetOfEnd());
	if (!FMath::IsNearlyEqual(RosterScroll->GetScrollOffset(), Held, 0.5f))
	{
		RosterScroll->SetScrollOffset(Held);
	}
}

bool UAcPreWorldScreen::ClickCreationControl(const FString& WidgetName)
{
	UWidget* Widget = WidgetTree ? AcUiKitChrome::Resolve(*WidgetTree, nullptr, WidgetName) : nullptr;
	if (UAcUiCheckBox* CheckBox = Cast<UAcUiCheckBox>(Widget))
	{
		// A click toggles a kit check box (the Load Decal tick), as the player's does.
		if (!CheckBox->GetIsEnabled() || !CheckBox->IsVisible())
		{
			return false;
		}
		CheckBox->SetIsChecked(!CheckBox->IsChecked());
		CheckBox->OnCheckStateChanged.Broadcast(CheckBox->IsChecked());
		return true;
	}
	UButton* Button = Cast<UButton>(Widget);
	if (!Button || !Button->GetIsEnabled() || !Button->IsVisible())
	{
		return false;
	}
	Button->OnClicked.Broadcast();
	return true;
}

bool UAcPreWorldScreen::IsDestructiveControl(const UWidget& Widget) const
{
	for (const UWidget* Destructive : {static_cast<const UWidget*>(DeleteButton),
		 static_cast<const UWidget*>(ConfirmDeleteButton), static_cast<const UWidget*>(SubmitCreateButton),
		 static_cast<const UWidget*>(ConfirmAttributesButton), static_cast<const UWidget*>(QuitButton),
		 static_cast<const UWidget*>(ServerListButton)})
	{
		if (Destructive == &Widget)
		{
			return true;
		}
	}
	return false;
}

FString UAcPreWorldScreen::DescribeCreationSkills() const
{
	TArray<FString> Parts;
	Parts.Add(FString::Printf(TEXT("credits=\"%s\""), CapacityText ? *CapacityText->GetText().ToString() : TEXT("")));
	Parts.Add(FString::Printf(TEXT("selected=%d"), SelectedCreationSkill));
	if (CreationSkillDetailReason && CreationSkillDetailReason->GetVisibility() != ESlateVisibility::Collapsed)
	{
		Parts.Add(FString::Printf(TEXT("reason=\"%s\""), *CreationSkillDetailReason->GetText().ToString()));
	}
	for (const TPair<int32, int32>& Entry : CreationSkillLaidOut)
	{
		const UAcUiListRow* Row = CreationSkillRows.FindRef(Entry.Key);
		const UAcUiButton* Lower = CreationSkillLowerButtons.FindRef(Entry.Key);
		const UAcUiButton* Raise = CreationSkillRaiseButtons.FindRef(Entry.Key);
		if (!Row)
		{
			continue;
		}
		Parts.Add(FString::Printf(TEXT("%d:\"%s\":%s:score=%s:lower=%s%s:raise=%s%s"), Entry.Key,
			*Row->GetCellText(SkillColumnName).ToString(), *PreWorldSkillSectionTitle(Entry.Value).ToString(),
			*Row->GetCellText(SkillColumnScore).ToString(), *Row->GetCellText(SkillColumnLower).ToString(),
			Lower && Lower->GetIsEnabled() ? TEXT("(on)") : TEXT("(off)"), *Row->GetCellText(SkillColumnRaise).ToString(),
			Raise && Raise->GetIsEnabled() ? TEXT("(on)") : TEXT("(off)")));
	}
	return FString::Join(Parts, TEXT(" "));
}

void UAcPreWorldScreen::GatherCreateSkillFacts(TArray<FAcCharacterCreateFact>& OutFacts) const
{
	const AcPreWorldCreationProposal& Draft = Domain->GetPresentedCreation();
	ESection Section = ESection::Hidden;
	for (const FPreWorldSkillLine& Line : GatherPreWorldSkills(*Domain))
	{
		if (Line.Section != ESection::Specialized && Line.Section != ESection::Trained)
		{
			continue;
		}
		if (Line.Section != Section)
		{
			Section = Line.Section;
			OutFacts.Add({PreWorldSkillSectionTitle(static_cast<int32>(Section)), FText(), true});
		}
		OutFacts.Add({FText::FromString(Line.Name), Line.Definition ? FText::AsNumber(
			AcPreWorldCreationSkills::SkillScore(Line.Definition, Draft, static_cast<uint32>(Line.SkillId))) : FText()});
	}
}
