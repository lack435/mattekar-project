#include "AcCharacterSelectStage.h"

#include "AcCharacterFigureTurn.h"
#include "AcCharacterScreenLoading.h"
#include "AcCharacterScreenScrim.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldRosterButton.h"
#include "AcPreWorldScreenInternal.h"
#include "AcProjectLinks.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiChevron.h"
#include "Kit/AcUiLabelFit.h"
#include "Kit/AcUiLevelFrame.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/ButtonSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

using EAcSelectRole = AcTextStyle::EAcTextRole;

static float AcSelectEaseOut(float Alpha)
{
	return FMath::InterpEaseOut(0.0f, 1.0f, FMath::Clamp(Alpha, 0.0f, 1.0f), 2.0f);
}

static void AcSelectSetShown(UWidget& Widget, bool bShown, ESlateVisibility Visible = ESlateVisibility::SelfHitTestInvisible)
{
	const ESlateVisibility Wanted = bShown ? Visible : ESlateVisibility::Collapsed;
	if (Widget.GetVisibility() != Wanted)
	{
		Widget.SetVisibility(Wanted);
	}
}

void UAcCharacterSelectStage::Build(UWidgetTree& InTree, UOverlay& Frame)
{
	Tree = &InTree;
	Shade = AcCharacterScreenStyle::AddLayer(InTree, Frame, TEXT("PreWorldSelectShade"));
	Layer = AcCharacterScreenStyle::AddLayer(InTree, Frame, TEXT("PreWorldSelectStage"));
	// The sky keeps its light: only a breath of shade at the top, and a pool behind the server's name.
	Scrims = {AcCharacterScreenStyle::AddScrim(InTree, *Shade, TEXT("PreWorldTopScrim"), EAcCharacterScreenEdge::Top,
		0.22f, 90.0f), AcCharacterScreenStyle::AddScrim(InTree, *Shade, TEXT("PreWorldBottomScrim"),
		EAcCharacterScreenEdge::Bottom, 0.88f, 450.0f)};

	BuildServerName(*Layer);
	BuildList(*Layer);

	Loading = NewObject<UAcCharacterScreenLoading>(this);
	Loading->Build(InTree, *Layer, TEXT("PreWorldSelect"));

	UtilityColumn = InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldSelectUtilities"));
	UOverlaySlot* UtilitySlot = Layer->AddChildToOverlay(UtilityColumn);
	UtilitySlot->SetHorizontalAlignment(HAlign_Left);
	UtilitySlot->SetVerticalAlignment(VAlign_Bottom);

	UHorizontalBox* StampRow = InTree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldSelectStampRow"));
	StampRow->SetVisibility(ESlateVisibility::HitTestInvisible);
	BuildStamp = AcPreWorldScreenPrivate::AddBuildStamp(InTree, *StampRow, TEXT("PreWorldSelectBuildStamp"));
	AcCharacterScreenStyle::ShadeOverScene(*BuildStamp);
	UOverlaySlot* StampSlot = Layer->AddChildToOverlay(StampRow);
	StampSlot->SetHorizontalAlignment(HAlign_Right);
	StampSlot->SetVerticalAlignment(VAlign_Bottom);

	Links = NewObject<UAcProjectLinks>(this);
	Links->Build(InTree, *Layer, TEXT("PreWorld"));

	// Over all of it but the question. A shade, not a fade: Slate draws a plate's outline at full strength whatever its
	// widget's opacity.
	QuestionShade = InTree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PreWorldSelectQuestionShade"));
	QuestionShade->SetVisibility(ESlateVisibility::HitTestInvisible);
	QuestionShade->SetRenderOpacity(0.0f);
	AcTextStyle::RegisterBrushColor(QuestionShade, AcTextStyle::EAcPaletteRole::Backdrop, 0.6f);
	UOverlaySlot* QuestionShadeSlot = Layer->AddChildToOverlay(QuestionShade);
	QuestionShadeSlot->SetHorizontalAlignment(HAlign_Fill);
	QuestionShadeSlot->SetVerticalAlignment(VAlign_Fill);
	BuildCentre(*Layer);
	Show(false, false);
}

UBorder* UAcCharacterSelectStage::MakeFadingRule(FName Name)
{
	UBorder* Rule = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), Name);
	Rule->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterBrushColor(Rule, AcTextStyle::EAcPaletteRole::Accent, 0.8f);
	USizeBox* Size = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name.ToString() + TEXT("Size")));
	Size->SetWidthOverride(64.0f);
	Size->SetHeightOverride(1.5f);
	Rule->SetContent(Size);
	return Rule;
}

void UAcCharacterSelectStage::BuildServerName(UOverlay& Frame)
{
	UHorizontalBox* Row = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("PreWorldServerRow"));
	Row->SetVisibility(ESlateVisibility::HitTestInvisible);
	ServerBlock = AcCharacterScreenStyle::ShadeBehind(*Tree, *Row, 0.26f);
	Row->AddChildToHorizontalBox(MakeFadingRule(TEXT("PreWorldServerRuleLeft")))->SetVerticalAlignment(VAlign_Center);
	ServerText = AcTextStyle::MakeText(Tree, TEXT("PreWorldServerName"), FText(), EAcSelectRole::Identity,
		AcCharacterScreenStyle::HeadingSize);
	// Pale, not gold: a dusk sky behind it is gold too.
	AcTextStyle::RegisterTextColor(ServerText, AcTextStyle::EAcPaletteRole::Text);
	AcCharacterScreenStyle::ShadeOverScene(*ServerText);
	UHorizontalBoxSlot* TextSlot = Row->AddChildToHorizontalBox(ServerText);
	TextSlot->SetPadding(FMargin(18.0f, 0.0f));
	TextSlot->SetVerticalAlignment(VAlign_Center);
	Row->AddChildToHorizontalBox(MakeFadingRule(TEXT("PreWorldServerRuleRight")))->SetVerticalAlignment(VAlign_Center);
	UOverlaySlot* RowSlot = Frame.AddChildToOverlay(ServerBlock);
	RowSlot->SetHorizontalAlignment(HAlign_Center);
	RowSlot->SetVerticalAlignment(VAlign_Top);
}

void UAcCharacterSelectStage::BuildList(UOverlay& Frame)
{
	ListBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldSelectList"));
	UBorder* Panel = AcCharacterScreenStyle::MakePanel(*Tree, TEXT("PreWorldSelectListPanel"));
	ListBox->SetContent(Panel);
	UVerticalBox* Column = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldSelectListColumn"));
	Panel->SetContent(Column);
	UTextBlock* Note = nullptr;
	Column->AddChildToVerticalBox(AcCharacterScreenStyle::MakeHeading(*Tree, TEXT("PreWorldSelectListHeading"),
		LOCTEXT("SelectListHeading", "Characters"), Note))->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
	CountText = Note;
	ListScroll = Tree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("PreWorldRosterListScroll"));
	// The panel is as tall as its list, up to the view's height; past that the list scrolls.
	// Its bar's room is taken from the panel's padding, so the rows keep the heading's and the buttons' width.
	static constexpr float BarRoom = 13.0f;
	UVerticalBoxSlot* ScrollSlot = Column->AddChildToVerticalBox(ListScroll);
	ScrollSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ScrollSlot->SetPadding(FMargin(0.0f, 0.0f, -BarRoom, 0.0f));
	ListFoot = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldSelectListFoot"));
	Column->AddChildToVerticalBox(ListFoot)->SetPadding(
		FMargin(0.0f, AcCharacterScreenStyle::GroupGap, 0.0f, 0.0f));
	UOverlaySlot* ListSlot = Frame.AddChildToOverlay(ListBox);
	ListSlot->SetHorizontalAlignment(HAlign_Right);
	ListSlot->SetVerticalAlignment(VAlign_Top);
}

void UAcCharacterSelectStage::BuildCentre(UOverlay& Frame)
{
	static constexpr float StepSize = 38.0f;
	CentreBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldSelectCentre"));
	UVerticalBox* Column = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
		TEXT("PreWorldSelectCentreColumn"));
	CentreBox->SetContent(Column);

	UHorizontalBox* Row = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("PreWorldSelectNameRow"));
	NameRow = Row;
	Previous = AcPreWorldScreenPrivate::MakeShellButton(*Tree, TEXT("PreWorldPrevious"),
		FText(), EAcUiButtonRole::Icon);
	Previous->SetAccessibleLabel(LOCTEXT("PreviousCharacter", "Previous character"));
	Next = AcPreWorldScreenPrivate::MakeShellButton(*Tree, TEXT("PreWorldNext"),
		FText(), EAcUiButtonRole::Icon);
	Next->SetAccessibleLabel(LOCTEXT("NextCharacter", "Next character"));
	for (UAcUiButton* Step : {Previous.Get(), Next.Get()})
	{
		UAcUiChevron* Chevron = Tree->ConstructWidget<UAcUiChevron>(UAcUiChevron::StaticClass(),
			FName(Step->GetName() + TEXT("Chevron")));
		Chevron->Configure(Step == Next, StepSize);
		Step->SetContent(Chevron);
	}
	NameText = AcTextStyle::MakeText(Tree, TEXT("PreWorldSelectName"), FText(), EAcSelectRole::Identity,
		AcCharacterScreenStyle::NameSize);
	NameText->SetJustification(ETextJustify::Center);
	AcCharacterScreenStyle::ShadeOverScene(*NameText);
	// A long name takes the room there is on one line, smaller.
	UAcUiLabelFit* NameFit = Tree->ConstructWidget<UAcUiLabelFit>(UAcUiLabelFit::StaticClass(), TEXT("PreWorldSelectNameFit"));
	NameFit->SetContent(NameText);
	Row->AddChildToHorizontalBox(Previous)->SetVerticalAlignment(VAlign_Center);
	UOverlay* ShadedName = CastChecked<UOverlay>(AcCharacterScreenStyle::ShadeBehind(*Tree, *NameFit, 0.6f));
	NameShade = ShadedName->GetChildAt(0);
	NameShade->SetRenderOpacity(0.0f);
	// It ends softly, past the name.
	CastChecked<UOverlaySlot>(NameShade->Slot)->SetPadding(FMargin(-60.0f, -12.0f));
	UHorizontalBoxSlot* NameSlot = Row->AddChildToHorizontalBox(ShadedName);
	NameSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	NameSlot->SetPadding(FMargin(16.0f, 0.0f));
	NameSlot->SetHorizontalAlignment(HAlign_Center);
	NameSlot->SetVerticalAlignment(VAlign_Center);
	Row->AddChildToHorizontalBox(Next)->SetVerticalAlignment(VAlign_Center);
	Column->AddChildToVerticalBox(Row);

	DetailText = AcTextStyle::MakeText(Tree, TEXT("PreWorldSelectDetail"), FText(), EAcSelectRole::Body,
		AcCharacterScreenStyle::BodySize);
	StatusText = AcTextStyle::MakeText(Tree, TEXT("PreWorldSelectStatus"), FText(), EAcSelectRole::Body,
		AcCharacterScreenStyle::BodySize);
	for (UTextBlock* Text : {DetailText.Get(), StatusText.Get()})
	{
		Text->SetJustification(ETextJustify::Center);
		Text->SetAutoWrapText(true);
		Text->SetVisibility(ESlateVisibility::HitTestInvisible);
		AcCharacterScreenStyle::ShadeOverScene(*Text);
		Column->AddChildToVerticalBox(Text)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
	}
	AcTextStyle::RegisterTextColor(StatusText, AcTextStyle::EAcPaletteRole::Accent);
	EnterSlot = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldSelectEnterSlot"));
	UVerticalBoxSlot* EnterRow = Column->AddChildToVerticalBox(EnterSlot);
	EnterRow->SetHorizontalAlignment(HAlign_Center);
	EnterRow->SetPadding(FMargin(0.0f, 18.0f, 0.0f, 0.0f));
	static constexpr float QuestionWidth = 440.0f;
	USizeBox* Question = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldSelectQuestion"));
	Question->SetWidthOverride(QuestionWidth);
	QuestionSlot = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldSelectQuestionSlot"));
	Question->SetContent(QuestionSlot);
	Column->AddChildToVerticalBox(Question)->SetHorizontalAlignment(HAlign_Center);

	UOverlaySlot* CentreSlot = Frame.AddChildToOverlay(CentreBox);
	CentreSlot->SetHorizontalAlignment(HAlign_Left);
	CentreSlot->SetVerticalAlignment(VAlign_Bottom);
}

void UAcCharacterSelectStage::PlaceEnter(UAcUiButton& Enter)
{
	EnterSlot->AddChildToVerticalBox(AcCharacterScreenStyle::FramePrimary(*Tree, Enter));
}

void UAcCharacterSelectStage::PlaceCreate(UAcUiButton& InCreate)
{
	Create = &InCreate;
	CreateFirst = AcCharacterScreenStyle::FramePrimary(*Tree, InCreate);
	EnterSlot->GetParent()->AddChild(CreateFirst);
	UVerticalBoxSlot* FirstSlot = CastChecked<UVerticalBoxSlot>(CreateFirst->Slot);
	FirstSlot->SetHorizontalAlignment(HAlign_Center);
	FirstSlot->SetPadding(CastChecked<UVerticalBoxSlot>(EnterSlot->Slot)->GetPadding());
	CreateUnderList = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateUnderList"));
	ListFoot->AddChildToVerticalBox(CreateUnderList);
	PresentCreate();
}

void UAcCharacterSelectStage::PresentCreate()
{
	USizeBox* const Place = bHasCharacters ? CreateUnderList : CreateFirst;
	if (Create && Create->GetParent() != Place)
	{
		const bool bHeld = Create->HasKeyboardFocus();
		Create->SetRole(bHasCharacters ? EAcUiButtonRole::Secondary : EAcUiButtonRole::Primary);
		Create->SetLuminous(!bHasCharacters, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
		Create->SetLabelSize(bHasCharacters ? 0 : AcCharacterScreenStyle::PrimaryLabelSize);
		Place->SetContent(Create);
		if (bHeld)
		{
			Create->SetKeyboardFocus();
		}
	}
}

void UAcCharacterSelectStage::DressRow(UAcPreWorldRosterButton& Row, int32 Slot, UTextBlock& RowName, UTextBlock& RowDetail)
{
	const FString Stem = Row.GetName();
	Row.SetQuiet(true);
	UHorizontalBox* Line = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Stem + TEXT("Line")));
	USizeBox* LevelBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Stem + TEXT("LevelBox")));
	LevelBox->SetMinDesiredWidth(52.0f);
	UAcUiLevelFrame* Level = Tree->ConstructWidget<UAcUiLevelFrame>(UAcUiLevelFrame::StaticClass(), FName(Stem + TEXT("Level")));
	LevelBox->SetContent(Level);
	UHorizontalBoxSlot* LevelSlot = Line->AddChildToHorizontalBox(LevelBox);
	LevelSlot->SetVerticalAlignment(VAlign_Center);
	LevelSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));

	UVerticalBox* Words = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Stem + TEXT("Words")));
	UTextBlock* When = AcTextStyle::MakeText(Tree, FName(Stem + TEXT("When")), FText(), EAcSelectRole::Caption,
		AcCharacterScreenStyle::RowFactSize);
	for (UTextBlock* Text : {&RowName, &RowDetail})
	{
		// Slate draws the ellipsis where the text meets a clip.
		Text->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		Text->SetClipping(EWidgetClipping::ClipToBounds);
	}
	for (UTextBlock* Text : {&RowDetail, When})
	{
		Text->SetAutoWrapText(false);
		Text->SetVisibility(ESlateVisibility::HitTestInvisible);
		AcTextStyle::RegisterTextColor(Text, AcTextStyle::EAcPaletteRole::TextMuted);
	}
	// The time shares the name's line: the heritage and place need the whole of theirs (#10062).
	UHorizontalBox* Top = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Stem + TEXT("Top")));
	Top->AddChildToHorizontalBox(&RowName)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	UHorizontalBoxSlot* WhenSlot = Top->AddChildToHorizontalBox(When);
	WhenSlot->SetPadding(FMargin(10.0f, 0.0f, 0.0f, 0.0f));
	WhenSlot->SetVerticalAlignment(VAlign_Center);
	Words->AddChildToVerticalBox(Top);
	Words->AddChildToVerticalBox(&RowDetail)->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 0.0f));
	UHorizontalBoxSlot* WordsSlot = Line->AddChildToHorizontalBox(Words);
	WordsSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	WordsSlot->SetVerticalAlignment(VAlign_Center);

	if (UButtonSlot* Content = Cast<UButtonSlot>(Row.SetContent(Line)))
	{
		Content->SetHorizontalAlignment(HAlign_Fill);
		Content->SetPadding(FMargin(0.0f));
	}
	RowLevels.SetNum(FMath::Max(RowLevels.Num(), Slot + 1));
	RowTimes.SetNum(FMath::Max(RowTimes.Num(), Slot + 1));
	RowLevels[Slot] = Level;
	RowTimes[Slot] = When;
}

void UAcCharacterSelectStage::PresentRow(int32 Slot, const FAcCharacterSelectRow& Row)
{
	if (!RowLevels.IsValidIndex(Slot))
	{
		return;
	}
	// Nobody seen here yet has a level, and an empty frame would say nothing. Its room stays while another row has one.
	RowLevels[Slot]->SetLevel(FMath::Max(Row.Level, 0));
	RowLevels[Slot]->SetRenderOpacity(Row.bUnavailable ? 0.5f : 1.0f);
	const bool bAnyLevel = RowLevels.ContainsByPredicate(
		[](const UAcUiLevelFrame* Level) { return Level && Level->GetLevel() > 0; });
	for (UAcUiLevelFrame* Level : RowLevels)
	{
		if (Level)
		{
			AcSelectSetShown(*Level->GetParent(), bAnyLevel, ESlateVisibility::HitTestInvisible);
		}
	}
	RowTimes[Slot]->SetText(Row.When);
}

void UAcCharacterSelectStage::Present(const FAcCharacterSelectView& View)
{
	ServerText->SetText(View.ServerName);
	AcSelectSetShown(*ServerBlock, !View.ServerName.IsEmpty(), ESlateVisibility::HitTestInvisible);
	CountText->SetText(View.Count);
	if (!NameText->GetText().EqualTo(View.Name))
	{
		NameText->SetText(View.Name);
		Change = 0.0f;
	}
	DetailText->SetText(View.Detail);
	if (StatusText->GetText().IsEmpty() && !View.Status.IsEmpty())
	{
		StatusArrival = 0.0f;
	}
	StatusText->SetText(View.Status);
	if (bWaiting && !View.bWaiting)
	{
		ControlsArrival = 0.0f;
	}
	bWaiting = View.bWaiting;
	if (View.bAsking && !bAsking)
	{
		AskedFootCover = GetFootCover();
	}
	bAsking = View.bAsking;
	if (!bWaiting)
	{
		bHasCharacters = View.bHasCharacters;
		PresentCreate();
	}
	const bool bNamed = !bWaiting && !bAsking;
	Loading->Say(bNamed ? View.OnTheWay : FText::GetEmpty());
	AcSelectSetShown(*NameRow, bNamed);
	AcSelectSetShown(*DetailText, bNamed && !View.Detail.IsEmpty(), ESlateVisibility::HitTestInvisible);
	AcSelectSetShown(*StatusText, !View.Status.IsEmpty(), ESlateVisibility::HitTestInvisible);
	AcSelectSetShown(*EnterSlot, bNamed && bHasCharacters);
	if (CreateFirst)
	{
		AcSelectSetShown(*CreateFirst, bNamed && !bHasCharacters);
	}
	AcSelectSetShown(*QuestionSlot->GetParent(), !bWaiting && bAsking);
	// The question is about the character standing there: nothing beside it can choose another meanwhile.
	const ESlateVisibility BesideShown = bAsking ? ESlateVisibility::HitTestInvisible : ESlateVisibility::SelfHitTestInvisible;
	AcSelectSetShown(*ListBox, !bWaiting && bHasCharacters, BesideShown);
	AcSelectSetShown(*UtilityColumn, !bWaiting, BesideShown);
	AcSelectSetShown(Links->GetRow(), !bWaiting, BesideShown);
	for (UAcUiButton* Step : {Previous.Get(), Next.Get()})
	{
		// Hidden, not collapsed: the name keeps its place.
		Step->SetVisibility(View.bCanStep ? ESlateVisibility::Visible : ESlateVisibility::Hidden);
	}
}

void UAcCharacterSelectStage::Show(bool bShow, bool bPassing)
{
	Presence.Show(bShow, bPassing);
	Presence.Apply(*Layer, *Shade, MostShown);
}

bool UAcCharacterSelectStage::Fit(const FVector2D& ViewSize)
{
	const float PanelWidth = AcCharacterScreenStyle::PanelWidthFor(ViewSize);
	const FVector2D Utilities(UtilityColumn->GetDesiredSize());
	const float LinksClearance = Links->FindClearance(AcCharacterScreenStyle::MarginFor(ViewSize), *BuildStamp);
	if (ViewSize.X <= 1.0 || (bFittedWithList == bHasCharacters && ViewSize.Equals(FittedView, 0.5) && Utilities.Equals(FittedUtilities, 0.5) &&
		FMath::IsNearlyEqual(PanelWidth, FittedPanelWidth) && FMath::IsNearlyEqual(LinksClearance, FittedLinksClearance, 0.5f)))
	{
		return false;
	}
	bFittedWithList = bHasCharacters;
	FittedView = ViewSize;
	FittedUtilities = Utilities;
	FittedPanelWidth = PanelWidth;
	FittedLinksClearance = LinksClearance;

	using namespace AcCharacterScreenStyle;
	const FColumns Columns = FindColumns(ViewSize, Utilities, bHasCharacters);
	const float Edge = Columns.Edge;
	const float Centre = Columns.Centre;
	const float CentreWidth = Columns.CentreWidth;
	FigureFraction = Centre / static_cast<float>(ViewSize.X);
	const auto Place = [](UWidget& Widget, const FMargin& Padding)
	{
		CastChecked<UOverlaySlot>(Widget.Slot)->SetPadding(Padding);
	};
	// Over the figure, as the name and Enter World are under it. A centred slot moves by its margin whole.
	Place(*ServerBlock, FMargin(0.0f, Edge * 0.7f, static_cast<float>(ViewSize.X) * 0.5f - Centre, 0.0f));
	ListBox->SetWidthOverride(PanelWidth);
	Links->Place(Edge, *BuildStamp);
	// Clear of Mattekar's own links in the corner under it.
	Place(*ListBox, FMargin(0.0f, Edge, Edge, LinksClearance));
	Place(*UtilityColumn, FMargin(Edge, 0.0f, 0.0f, Edge));
	Place(*BuildStamp->GetParent(), FMargin(0.0f, 0.0f, Edge, StampFootFor(Edge)));

	CentreBox->SetWidthOverride(CentreWidth);
	Place(*CentreBox, FMargin(Centre - CentreWidth * 0.5f, 0.0f, 0.0f,
		Columns.bLifted ? Edge + static_cast<float>(Utilities.Y) + GroupGap : Edge));
	Loading->Fit(Centre - CentreWidth * 0.5f, CentreWidth);
	// Asked of the tip's own width, shown or not, so hiding it never makes room for it.
	bTipRoom = ViewSize.Y >= 700.0 &&
		!FindColumns(ViewSize, FVector2D(FMath::Max(static_cast<double>(TipWidth), Utilities.X), Utilities.Y),
			bHasCharacters).bLifted;
	return true;
}

bool UAcCharacterSelectStage::IsOverPanels(const FVector2D& ScreenPosition) const
{
	return FAcCharacterFigureTurn::IsOverAny({ListBox.Get(), QuestionSlot->GetParent()}, ScreenPosition);
}

float UAcCharacterSelectStage::GetHeadCover() const
{
	/** What the hair a figure is given room for stands over a person's head, as a share of the person. */
	static constexpr float HighHair = 0.08f;
	if (FittedView.Y <= 1.0)
	{
		return 0.0f;
	}
	// The head keeps clear of it and only high hair comes nearer: at the usual text size that is the spot's own framing.
	const float Head = AcCharacterScreenStyle::HeadClear + static_cast<float>((ServerBlock->GetDesiredSize().Y +
		CastChecked<UOverlaySlot>(ServerBlock->Slot)->GetPadding().Top) / FittedView.Y);
	return FMath::Max(0.0f, Head - HighHair * FMath::Max(0.0f, 1.0f - GetFootCover() - Head));
}

float UAcCharacterSelectStage::GetOwnFootCover() const
{
	return FittedView.Y > 1.0 ? static_cast<float>((CentreBox->GetDesiredSize().Y +
		CastChecked<UOverlaySlot>(CentreBox->Slot)->GetPadding().Bottom) / FittedView.Y) : 0.0f;
}

float UAcCharacterSelectStage::GetFootCover() const
{
	if (bAsking)
	{
		return AskedFootCover;
	}
	if (FittedView.Y <= 1.0)
	{
		return 0.0f;
	}
	const float OwnHeight = static_cast<float>(CentreBox->GetDesiredSize().Y) +
		CastChecked<UOverlaySlot>(CentreBox->Slot)->GetPadding().Bottom;
	// Match the server list's Account caption and dropdown so the figure's feet stay put from server select to select (#9909).
	// If Detail wraps onto extra lines, absorb that extra height rather than lifting the figure past the server list's floor.
	const float TextScale = AcUiPresentation::GetTextScale();
	const float SingleLineDetail = static_cast<float>(AcCharacterScreenStyle::BodySize) * TextScale * 1.5f;
	const float DetailExtra = DetailText && DetailText->GetVisibility() != ESlateVisibility::Collapsed
		? FMath::Max(0.0f, static_cast<float>(DetailText->GetDesiredSize().Y) - SingleLineDetail) : 0.0f;
	const float AccountReserve = FMath::Max(0.0f, 7.0f + 66.0f * TextScale - DetailExtra);
	return (OwnHeight + AccountReserve) / static_cast<float>(FittedView.Y);
}

/** The shade and the edges' words leave this fast on the way into the world. */
static constexpr float DressingFadeSeconds = 0.9f;

void UAcCharacterSelectStage::Tick(float DeltaSeconds, bool bNoticeOver)
{
	using namespace AcCharacterScreenStyle;
	ServerLight = FMath::FInterpConstantTo(ServerLight, bNoticeOver ? 0.0f : 1.0f, DeltaSeconds, 1.0f / ChangeFadeSeconds);
	Dressing = FMath::FInterpConstantTo(Dressing, bWaiting ? 0.0f : 1.0f, DeltaSeconds, 1.0f / DressingFadeSeconds);
	const float Dressed = FMath::SmoothStep(0.0f, 1.0f, Dressing);
	StatusArrival = FMath::Min(1.0f, StatusArrival + DeltaSeconds / InterfaceFadeSeconds);
	const float StatusShare = AcSelectEaseOut(StatusArrival);
	for (UWidget* Scrim : Scrims)
	{
		// What a slow entry says needs its shade back.
		Scrim->SetRenderOpacity(FMath::Max(Dressed, StatusText->GetText().IsEmpty() ? 0.0f : StatusShare));
	}
	BuildStamp->SetRenderOpacity(Dressed);
	ServerBlock->SetRenderOpacity(ServerLight * Dressed);
	StatusText->SetRenderOpacity(StatusShare);
	Presence.Tick(DeltaSeconds);
	ControlsArrival = FMath::Min(1.0f, ControlsArrival + DeltaSeconds / InterfaceFadeSeconds);
	Change = FMath::Min(1.0f, Change + DeltaSeconds / ChangeFadeSeconds);
	Presence.Apply(*Layer, *Shade, MostShown);
	Asked = FMath::FInterpConstantTo(Asked, bAsking ? 1.0f : 0.0f, DeltaSeconds, 1.0f / ChangeFadeSeconds);
	QuestionShade->SetRenderOpacity(AcSelectEaseOut(Asked));
	const float Controls = AcSelectEaseOut(ControlsArrival);
	ListBox->SetRenderOpacity(Controls);
	UtilityColumn->SetRenderOpacity(Controls);
	Links->GetRow().SetRenderOpacity(Controls);
	AcCharacterScreenStyle::FadeEdges(*Layer, EdgesShown, Controls * FMath::Min(Presence.GetInterfaceShare(), MostShown));
	// The new name is there at once, and settles.
	const float Words = FMath::Lerp(0.35f, 1.0f, AcSelectEaseOut(Change));
	NameText->SetRenderOpacity(Words);
	NameShade->SetRenderOpacity(FMath::SmoothStep(0.25f, 0.45f, GetOwnFootCover()));
	DetailText->SetRenderOpacity(Words);
	Loading->Tick(DeltaSeconds, static_cast<float>(CentreBox->GetDesiredSize().Y) +
		CastChecked<UOverlaySlot>(CentreBox->Slot)->GetPadding().Bottom,
		UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
}

#undef LOCTEXT_NAMESPACE
