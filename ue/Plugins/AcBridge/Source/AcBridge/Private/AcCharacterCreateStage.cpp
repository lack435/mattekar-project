#include "AcCharacterCreateStage.h"

#include "AcCharacterCreateChoices.h"
#include "AcCharacterCreateGear.h"
#include "AcCharacterCreateRail.h"
#include "AcCharacterCreateViewIcon.h"
#include "AcCharacterScreenScrim.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiTabStrip.h"
#include "MattekarPlayerSettings.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScaleBox.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

using EAcCreateRole = AcTextStyle::EAcTextRole;

/** The bottom row's height, its primary action's too: they stand side by side here. */
static constexpr float CreateActionHeight = 52.0f;
/** The plate behind the icons that turn and zoom the figure, whatever ground is behind them. */
static constexpr float CreateViewBarPadding = 10.0f;
/** How long the figure takes to settle in the middle of what a step's panels leave free. */
static constexpr float CreateFigureSpeed = 5.0f;
/** Between a panel's heading and what is in it. */
static constexpr float HeadingGap = 10.0f;
/** The icons that turn and zoom the figure. */
static constexpr float CreateViewIconSize = 22.0f;

static void CreateSetShown(UWidget& Widget, bool bShown, ESlateVisibility Visible = ESlateVisibility::SelfHitTestInvisible)
{
	const ESlateVisibility Wanted = bShown ? Visible : ESlateVisibility::Collapsed;
	if (Widget.GetVisibility() != Wanted)
	{
		Widget.SetVisibility(Wanted);
	}
}

/** Button as the primary action, in the bottom row: its glow, and the row's own height. */
static USizeBox* FrameRowPrimary(UWidgetTree& Tree, UAcUiButton& Button)
{
	USizeBox* Box = AcCharacterScreenStyle::FramePrimary(Tree, Button);
	Box->ClearWidthOverride();
	Box->SetMinDesiredHeight(CreateActionHeight);
	// The row's own label size: a larger one makes it the taller button again.
	Button.SetLabelSize(0);
	return Box;
}

static float CreateEaseOut(float Alpha)
{
	return FMath::InterpEaseOut(0.0f, 1.0f, FMath::Clamp(Alpha, 0.0f, 1.0f), 2.0f);
}

void UAcCharacterCreateStage::Build(UWidgetTree& InTree, UOverlay& Frame)
{
	Tree = &InTree;
	Shade = AcCharacterScreenStyle::AddLayer(InTree, Frame, TEXT("PreWorldCreateShade"));
	Layer = AcCharacterScreenStyle::AddLayer(InTree, Frame, TEXT("PreWorldCreateStage"));
	AcCharacterScreenStyle::AddScrim(InTree, *Shade, TEXT("PreWorldCreateTopScrim"), EAcCharacterScreenEdge::Top, 0.62f, 190.0f);
	AcCharacterScreenStyle::AddScrim(InTree, *Shade, TEXT("PreWorldCreateBottomScrim"), EAcCharacterScreenEdge::Bottom,
		0.7f, 300.0f);

	StepsColumn = InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateSteps"));
	UOverlaySlot* StepsSlot = Layer->AddChildToOverlay(StepsColumn);
	StepsSlot->SetHorizontalAlignment(HAlign_Center);
	StepsSlot->SetVerticalAlignment(VAlign_Top);

	LeftPanel = BuildPanel(*Layer, TEXT("PreWorldCreateLeft"), true);
	RightPanel = BuildPanel(*Layer, TEXT("PreWorldCreateRight"), false);
	RowsColumn = InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateRows"));
	BuildBottom(*Layer);
	Show(false, false);
}

UScrollBox* UAcCharacterCreateStage::AddScroll(UVerticalBox& Column, FName Name, UWidget& Content)
{
	UScrollBox* Scroll = Tree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), Name);
	Scroll->AddChild(&Content);
	Column.AddChildToVerticalBox(Scroll)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	return Scroll;
}

USizeBox* UAcCharacterCreateStage::BuildPanel(UOverlay& Frame, const TCHAR* Stem, bool bLeft)
{
	const FString Name(Stem);
	const auto MakeBox = [this, &Name](const TCHAR* Suffix)
	{
		return Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Name + Suffix));
	};
	const auto MakeLore = [this, &Name]()
	{
		UTextBlock* Lore = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Lore")), FText(), EAcCreateRole::Body,
			AcCharacterScreenStyle::BodySize);
		Lore->SetAutoWrapText(true);
		Lore->SetLineHeightPercentage(1.12f);
		return Lore;
	};
	USizeBox* Box = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("Box")));
	UBorder* Panel = AcCharacterScreenStyle::MakePanel(*Tree, FName(Name + TEXT("Panel")));
	if (bLeft)
	{
		Box->SetContent(Panel);
	}
	else
	{
		// The gear keeps its height under the panel, which gives way when there is too little.
		RightBorder = Panel;
		UVerticalBox* Stack = MakeBox(TEXT("Stack"));
		Stack->AddChildToVerticalBox(Panel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		Gear = NewObject<UAcCharacterCreateGear>(this);
		Gear->Build(*Tree, *Stack);
		Box->SetContent(Stack);
	}
	UVerticalBox* Column = MakeBox(TEXT("Column"));
	Panel->SetContent(Column);
	UTextBlock* Note = nullptr;
	UVerticalBox* Heading = AcCharacterScreenStyle::MakeHeading(*Tree, FName(Name + TEXT("Heading")), FText(), Note);
	Column->AddChildToVerticalBox(Heading)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, HeadingGap));
	UTextBlock* Title = CastChecked<UTextBlock>(Note->GetParent()->GetChildAt(0));
	if (bLeft)
	{
		LeftColumn = Column;
		LeftHeading = Heading;
		LeftTitle = Title;
		LeftNote = Note;
		Genders = Tree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("CreationGenders"));
		Genders->SetShellFocusable(true);
		Genders->SetStyle(EAcUiTabStripStyle::Segmented);
		Column->AddChildToVerticalBox(Genders)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 10.0f));
		UVerticalBox* Lists = MakeBox(TEXT("Lists"));
		HeritageBox = MakeBox(TEXT("Heritages"));
		ProfessionBox = MakeBox(TEXT("Professions"));
		TownBox = MakeBox(TEXT("Towns"));
		Heritages = NewObject<UAcCharacterCreateChoices>(this);
		Heritages->Build(*Tree, *HeritageBox, TEXT("CreationHeritageRow"));
		Professions = NewObject<UAcCharacterCreateChoices>(this);
		Professions->Build(*Tree, *ProfessionBox, TEXT("CreationProfessionRow"));
		Towns = NewObject<UAcCharacterCreateChoices>(this);
		Towns->Build(*Tree, *TownBox, TEXT("CreationTownRow"));
		for (UVerticalBox* List : {HeritageBox.Get(), ProfessionBox.Get(), TownBox.Get()})
		{
			Lists->AddChildToVerticalBox(List);
		}
		// Under the list and in its scroll: large text would otherwise leave the list no room.
		LeftLore = MakeLore();
		Lists->AddChildToVerticalBox(LeftLore)->SetPadding(
			FMargin(0.0f, AcCharacterScreenStyle::GroupGap, 0.0f, 0.0f));
		ChoiceScroll = AddScroll(*Column, TEXT("PreWorldCreateChoiceScroll"), *Lists);
		MapHolder = MakeBox(TEXT("Map"));
		Column->AddChildToVerticalBox(MapHolder)->SetPadding(
			FMargin(0.0f, AcCharacterScreenStyle::GroupGap, 0.0f, 0.0f));
		LeftFactsBox = MakeBox(TEXT("Facts"));
		LeftFactsScroll = AddScroll(*Column, TEXT("PreWorldCreateFactsScroll"), *LeftFactsBox);
	}
	else
	{
		RightColumn = Column;
		RightHeading = Heading;
		RightTitle = Title;
		RightLore = MakeLore();
		RightLoreScroll = AddScroll(*Column, TEXT("PreWorldCreateLoreScroll"), *RightLore);
		ClothingBox = MakeBox(TEXT("Clothing"));
		ClothingScroll = AddScroll(*Column, TEXT("PreWorldCreateClothingScroll"), *ClothingBox);
		RightFactsBox = MakeBox(TEXT("Facts"));
		RightFactsScroll = AddScroll(*Column, TEXT("PreWorldCreateSkillFactsScroll"), *RightFactsBox);
	}
	UOverlaySlot* BoxSlot = Frame.AddChildToOverlay(Box);
	BoxSlot->SetHorizontalAlignment(bLeft ? HAlign_Left : HAlign_Right);
	BoxSlot->SetVerticalAlignment(VAlign_Top);
	return Box;
}

void UAcCharacterCreateStage::BuildBottom(UOverlay& Frame)
{
	LeftActions = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateLeftActions"));
	LeftActionRow = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldCreateLeftActionRow"));
	LeftActions->SetContent(LeftActionRow);
	UOverlaySlot* LeftSlot = Frame.AddChildToOverlay(LeftActions);
	LeftSlot->SetHorizontalAlignment(HAlign_Left);
	LeftSlot->SetVerticalAlignment(VAlign_Bottom);

	RightActions = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateRightActions"));
	UHorizontalBox* Row = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldCreateRightActionRow"));
	RightActions->SetContent(Row);
	Back = AcPreWorldScreenPrivate::MakeShellButton(*Tree, TEXT("CreationBack"), LOCTEXT("CreationBack", "Back"),
		EAcUiButtonRole::Secondary);
	USizeBox* BackBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("CreationBackBox"));
	BackBox->SetMinDesiredHeight(CreateActionHeight);
	BackBox->SetContent(Back);
	UHorizontalBoxSlot* BackSlot = Row->AddChildToHorizontalBox(BackBox);
	FSlateChildSize BackSize(ESlateSizeRule::Fill);
	BackSize.Value = 0.5f;
	BackSlot->SetSize(BackSize);
	BackSlot->SetVerticalAlignment(VAlign_Bottom);
	BackSlot->SetPadding(FMargin(0.0f, 0.0f, AcCharacterScreenStyle::GroupGap, 0.0f));
	Next = AcPreWorldScreenPrivate::MakeShellButton(*Tree, TEXT("CreationNext"), LOCTEXT("CreationNext", "Next"),
		EAcUiButtonRole::Primary);
	USizeBox* NextBox = FrameRowPrimary(*Tree, *Next);
	Primaries.Add(Next);
	SubmitHolder = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateSubmit"));
	for (UWidget* Primary : {static_cast<UWidget*>(NextBox), static_cast<UWidget*>(SubmitHolder)})
	{
		UHorizontalBoxSlot* PrimarySlot = Row->AddChildToHorizontalBox(Primary);
		PrimarySlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		PrimarySlot->SetVerticalAlignment(VAlign_Bottom);
	}
	UOverlaySlot* RightSlot = Frame.AddChildToOverlay(RightActions);
	RightSlot->SetHorizontalAlignment(HAlign_Right);
	RightSlot->SetVerticalAlignment(VAlign_Bottom);

	CentreBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateCentre"));
	CentreColumn = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateCentreColumn"));
	CentreBox->SetContent(CentreColumn);
	UOverlaySlot* CentreSlot = Frame.AddChildToOverlay(CentreBox);
	CentreSlot->SetHorizontalAlignment(HAlign_Left);
	CentreSlot->SetVerticalAlignment(VAlign_Bottom);
}

void UAcCharacterCreateStage::PlaceSteps(UAcUiTabStrip& Steps)
{
	// Centred, it is given what it asks for, so it must ask for one line's width.
	Steps.SetKeepsOneLine(true);
	StepsColumn->AddChildToVerticalBox(&Steps);
	Rail = Tree->ConstructWidget<UAcCharacterCreateRail>(
		UAcCharacterCreateRail::StaticClass(), TEXT("PreWorldCreateRail"));
	Rail->Follow(Steps);
	Rail->SetVisibility(ESlateVisibility::HitTestInvisible);
	StepsColumn->AddChildToVerticalBox(Rail)->SetHorizontalAlignment(HAlign_Fill);
}

void UAcCharacterCreateStage::PlaceName(UEditableTextBox& Name, UWidget& FigureControls)
{
	// Large text can make the row wider than the room between the panels; Fit scales it, in the pass it lays out.
	ControlsFit = Tree->ConstructWidget<UScaleBox>(UScaleBox::StaticClass(), TEXT("PreWorldCreateFigureControls"));
	ControlsFit->SetStretch(EStretch::UserSpecified);
	ControlsFit->SetContent(&FigureControls);
	using EIcon = EAcCharacterCreateViewIcon;
	const struct
	{
		const TCHAR* Button;
		EIcon Icon;
		FText Says;
	} Views[] = {
		{TEXT("PreviewRotateLeft"), EIcon::TurnLeft, LOCTEXT("CreateTurnLeft", "Turn Left")},
		{TEXT("PreviewRotateRight"), EIcon::TurnRight, LOCTEXT("CreateTurnRight", "Turn Right")},
		{TEXT("PreviewZoomIn"), EIcon::ZoomIn, LOCTEXT("CreateZoomIn", "Closer")},
		{TEXT("PreviewZoomOut"), EIcon::ZoomOut, LOCTEXT("CreateZoomOut", "Farther")},
		{TEXT("PreviewReset"), EIcon::Reset, LOCTEXT("CreateResetView", "Reset View")}};
	// The row is in no tree yet, so its buttons are found in it.
	const TArray<UWidget*> RowButtons = CastChecked<UPanelWidget>(&FigureControls)->GetAllChildren();
	for (const auto& View : Views)
	{
		UWidget* const* Found = RowButtons.FindByPredicate(
			[&View](const UWidget* Child) { return Child->GetFName() == View.Button; });
		if (UAcUiButton* Button = Found ? Cast<UAcUiButton>(*Found) : nullptr)
		{
			UAcCharacterCreateViewIcon* Icon = Tree->ConstructWidget<UAcCharacterCreateViewIcon>(
				UAcCharacterCreateViewIcon::StaticClass(), FName(Button->GetName() + TEXT("Icon")));
			Icon->Configure(View.Icon, CreateViewIconSize);
			Button->SetRole(EAcUiButtonRole::Icon);
			Button->SetAccessibleLabel(View.Says);
			Button->SetContent(Icon);
		}
	}
	UBorder* Bar = AcCharacterScreenStyle::MakePanel(*Tree, TEXT("PreWorldCreateViewBar"));
	Bar->SetPadding(FMargin(CreateViewBarPadding, 2.0f));
	Bar->SetContent(ControlsFit);
	UVerticalBoxSlot* ControlsSlot = CentreColumn->AddChildToVerticalBox(Bar);
	ControlsSlot->SetHorizontalAlignment(HAlign_Center);
	ControlsSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	StatusText = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateStatus"), FText(), EAcCreateRole::Body,
		AcCharacterScreenStyle::BodySize);
	StatusText->SetJustification(ETextJustify::Center);
	StatusText->SetAutoWrapText(true);
	AcCharacterScreenStyle::ShadeOverScene(*StatusText);
	CentreColumn->AddChildToVerticalBox(StatusText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	USizeBox* NameHeight = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateNameBox"));
	NameHeight->SetMinDesiredHeight(CreateActionHeight);
	NameHeight->SetContent(&Name);
	// Short: at the largest text the box is narrow.
	Name.SetHintText(LOCTEXT("CreateNameHint", "Name"));
	Name.SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterControlFont(&Name, EAcCreateRole::Identity, AcTextStyle::EAcTextSurface::Shell,
		AcCharacterScreenStyle::RowNameSize);
	CentreColumn->AddChildToVerticalBox(NameHeight);
}

void UAcCharacterCreateStage::PlaceActions(UAcUiButton& Cancel, UAcUiButton& Randomize, UAcUiButton& Submit,
	UAcUiButton& Confirm)
{
	for (UAcUiButton* Button : {&Cancel, &Randomize})
	{
		USizeBox* Height = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(),
			FName(Button->GetName() + TEXT("Box")));
		Height->SetMinDesiredHeight(CreateActionHeight);
		Height->SetContent(Button);
		UHorizontalBoxSlot* ButtonSlot = LeftActionRow->AddChildToHorizontalBox(Height);
		ButtonSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		ButtonSlot->SetPadding(FMargin(0.0f, 0.0f, Button == &Cancel ? AcCharacterScreenStyle::GroupGap : 0.0f, 0.0f));
	}
	for (UAcUiButton* Button : {&Submit, &Confirm})
	{
		Primaries.Add(Button);
		// The button's own visibility says which of the two applies; the other's box takes no room.
		SubmitHolder->AddChildToVerticalBox(FrameRowPrimary(*Tree, *Button));
	}
}

void UAcCharacterCreateStage::PlaceRows(UWidget& Points, UScrollBox& Rows)
{
	RowsColumn->AddChildToVerticalBox(&Points)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	RowsColumn->AddChildToVerticalBox(&Rows)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Gear->SetScroll(Rows);
}

void UAcCharacterCreateStage::PlaceSkillDetail(UScrollBox& Detail)
{
	SkillDetail = &Detail;
	RightColumn->AddChildToVerticalBox(&Detail)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
}

void UAcCharacterCreateStage::PlaceMap(UWidget& MapBlock)
{
	MapHolder->AddChildToVerticalBox(&MapBlock)->SetHorizontalAlignment(HAlign_Center);
}

void UAcCharacterCreateStage::ShowFacts(UVerticalBox& Box, TArray<TObjectPtr<UHorizontalBox>>& Lines,
	const TArray<FAcCharacterCreateFact>& Facts)
{
	while (Lines.Num() < Facts.Num())
	{
		const FString Name = FString::Printf(TEXT("%sLine%d"), *Box.GetName(), Lines.Num());
		UHorizontalBox* Line = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
		UTextBlock* Label = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Label")), FText(), EAcCreateRole::Body,
			AcCharacterScreenStyle::BodySize);
		UTextBlock* Value = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Value")), FText(), EAcCreateRole::Body,
			AcCharacterScreenStyle::BodySize);
		Label->SetAutoWrapText(false);
		Label->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
		// Wrapped, it would keep the width of the shorter value it had before.
		Value->SetAutoWrapText(false);
		UHorizontalBoxSlot* LabelSlot = Line->AddChildToHorizontalBox(Label);
		LabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		LabelSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
		Line->AddChildToHorizontalBox(Value);
		Box.AddChildToVerticalBox(Line);
		Lines.Add(Line);
	}
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		CreateSetShown(*Lines[Index], Index < Facts.Num(), ESlateVisibility::HitTestInvisible);
		if (Index >= Facts.Num())
		{
			continue;
		}
		const FAcCharacterCreateFact& Fact = Facts[Index];
		UTextBlock* Label = CastChecked<UTextBlock>(Lines[Index]->GetChildAt(0));
		UTextBlock* Value = CastChecked<UTextBlock>(Lines[Index]->GetChildAt(1));
		Label->SetText(Fact.Label);
		Value->SetText(Fact.Value);
		AcTextStyle::RegisterTextColor(Label, Fact.bHeading ? AcTextStyle::EAcPaletteRole::Accent
			: AcTextStyle::EAcPaletteRole::TextMuted);
		AcTextStyle::RegisterTextColor(Value, Fact.bOpen ? AcTextStyle::EAcPaletteRole::Accent
			: AcTextStyle::EAcPaletteRole::Text);
		CastChecked<UVerticalBoxSlot>(Lines[Index]->Slot)->SetPadding(
			FMargin(0.0f, Fact.bHeading && Index > 0 ? AcCharacterScreenStyle::GroupGap : 0.0f, 0.0f, 4.0f));
	}
}

void UAcCharacterCreateStage::Present(const FAcCharacterCreateView& View)
{
	using EStep = EAcCharacterCreateStep;
	if (Step != View.Step)
	{
		Change = 0.0f;
	}
	Step = View.Step;
	// A character left here and come back to has been through the steps before.
	SeenSteps |= SeenSteps == 0 ? (2u << static_cast<uint32>(Step)) - 1u : 1u << static_cast<uint32>(Step);
	if (Rail)
	{
		Rail->SetSeen(SeenSteps);
	}
	const bool bList = Step == EStep::Heritage || Step == EStep::Profession || Step == EStep::Town;
	const bool bAttributes = Step == EStep::Profession;
	const bool bRows = bAttributes || Step == EStep::Skills || Step == EStep::Appearance;

	LeftTitle->SetText(View.LeftTitle);
	LeftNote->SetText(View.LeftNote);
	RightTitle->SetText(View.RightTitle);
	CreateSetShown(*LeftHeading, !View.LeftTitle.IsEmpty(), ESlateVisibility::HitTestInvisible);
	CreateSetShown(*RightHeading, !View.RightTitle.IsEmpty(), ESlateVisibility::HitTestInvisible);
	CreateSetShown(*Genders, Step == EStep::Heritage);
	CreateSetShown(*ChoiceScroll, bList, ESlateVisibility::Visible);
	CreateSetShown(*HeritageBox, Step == EStep::Heritage);
	CreateSetShown(*ProfessionBox, Step == EStep::Profession);
	CreateSetShown(*TownBox, Step == EStep::Town);

	UVerticalBox* RowsHome = bAttributes ? RightColumn : LeftColumn;
	if (RowsColumn->GetParent() != RowsHome)
	{
		RowsHome->AddChildToVerticalBox(RowsColumn)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}
	CreateSetShown(*RowsColumn, bRows);

	LeftLore->SetText(bAttributes ? View.Lore : FText());
	CreateSetShown(*LeftLore, bAttributes && !View.Lore.IsEmpty(), ESlateVisibility::HitTestInvisible);
	if (!RightLore->GetText().EqualTo(View.Lore))
	{
		RightLore->SetText(View.Lore);
		RightLoreScroll->ScrollToStart();
	}
	CreateSetShown(*RightLoreScroll, !bAttributes && !View.Lore.IsEmpty(), ESlateVisibility::Visible);
	CreateSetShown(*MapHolder, Step == EStep::Town);
	CreateSetShown(*ClothingScroll, Step == EStep::Appearance, ESlateVisibility::Visible);
	if (SkillDetail)
	{
		CreateSetShown(*SkillDetail, Step == EStep::Skills, ESlateVisibility::Visible);
	}
	ShowFacts(*LeftFactsBox, LeftFactLines, View.LeftFacts);
	ShowFacts(*RightFactsBox, RightFactLines, View.RightFacts);
	CreateSetShown(*LeftFactsScroll, !View.LeftFacts.IsEmpty(), ESlateVisibility::Visible);
	CreateSetShown(*RightFactsScroll, !View.RightFacts.IsEmpty(), ESlateVisibility::Visible);
	CreateSetShown(*RightPanel, View.bRightPanel);
	Gear->Show(View.Gear);

	// Hidden, not collapsed: the primary action keeps its place from step to step.
	Back->SetVisibility(Step == EStep::Heritage ? ESlateVisibility::Hidden : ESlateVisibility::Visible);
	CreateSetShown(*Next->GetParent(), Step != EStep::Summary);
	CreateSetShown(*SubmitHolder, Step == EStep::Summary);

	StatusText->SetText(View.Status);
	AcTextStyle::RegisterTextColor(StatusText, View.bStatusIsError ? AcTextStyle::EAcPaletteRole::Negative
		: AcTextStyle::EAcPaletteRole::Text);
	CreateSetShown(*StatusText, !View.Status.IsEmpty(), ESlateVisibility::HitTestInvisible);
}

void UAcCharacterCreateStage::Show(bool bShow, bool bPassing)
{
	if (!bShow)
	{
		SeenSteps = 0;
	}
	Presence.Show(bShow, bPassing);
	Presence.Apply(*Layer, *Shade);
}

bool UAcCharacterCreateStage::Fit(const FVector2D& ViewSize)
{
	const float PanelWidth = AcCharacterScreenStyle::PanelWidthFor(ViewSize);
	const float StepsHeight = static_cast<float>(StepsColumn->GetDesiredSize().Y);
	// Its text measures a little differently once scaled, so a small change in it is the scale's own and refits nothing.
	const float ControlsWidth = static_cast<float>(ControlsFit->GetContent()->GetDesiredSize().X);
	const float TownsHeight = static_cast<float>(TownBox->GetDesiredSize().Y);
	Gear->Fit(RightRoom - static_cast<float>(RightBorder->GetDesiredSize().Y));
	if (ViewSize.X <= 1.0 || (ViewSize.Equals(FittedView, 0.5) && FMath::IsNearlyEqual(StepsHeight, FittedSteps, 0.5f) &&
		FMath::IsNearlyEqual(PanelWidth, FittedPanelWidth) &&
		FMath::IsNearlyEqual(ControlsWidth, FittedControls, 0.04f * FMath::Abs(FittedControls)) && Step == FittedStep &&
		FMath::IsNearlyEqual(TownsHeight, FittedTowns, 0.5f)))
	{
		return false;
	}
	const bool bFirst = FittedView.IsZero();
	FittedView = ViewSize;
	FittedSteps = StepsHeight;
	FittedPanelWidth = PanelWidth;
	FittedControls = ControlsWidth;
	FittedStep = Step;
	FittedTowns = TownsHeight;

	using namespace AcCharacterScreenStyle;
	const float Width = static_cast<float>(ViewSize.X);
	const float Edge = MarginFor(ViewSize);
	const auto Place = [](UWidget& Widget, const FMargin& Padding)
	{
		CastChecked<UOverlaySlot>(Widget.Slot)->SetPadding(Padding);
	};
	const float Top = Edge * 0.5f;
	Place(*StepsColumn, FMargin(Edge, Top, Edge, 0.0f));

	// A step that is a list of numbers to work through gets a wider panel; the figure stays in the middle of the rest.
	// The skills need room for the longest name, "Creature Enchantment", beside their numbers.
	const float WideScale = Step == EAcCharacterCreateStep::Skills ? 1.37f : 1.22f;
	const float Wide = FMath::Max(PanelWidth, FMath::Min(PanelWidth * WideScale, Width * 0.42f));
	const float LeftWidth = Step == EAcCharacterCreateStep::Skills ? Wide : PanelWidth;
	const float RightWidth = Step == EAcCharacterCreateStep::Profession ? Wide : PanelWidth;
	const float PanelTop = Top + StepsHeight + GroupGap;
	const float PanelBottom = Edge + CreateActionHeight + GroupGap;
	RightRoom = static_cast<float>(ViewSize.Y) - PanelTop - PanelBottom;
	LeftPanel->SetWidthOverride(LeftWidth);
	RightPanel->SetWidthOverride(RightWidth);
	Place(*LeftPanel, FMargin(Edge, PanelTop, 0.0f, PanelBottom));
	Place(*RightPanel, FMargin(0.0f, PanelTop, Edge, PanelBottom));
	LeftActions->SetWidthOverride(PanelWidth);
	RightActions->SetWidthOverride(PanelWidth);
	Place(*LeftActions, FMargin(Edge, 0.0f, 0.0f, Edge));
	Place(*RightActions, FMargin(0.0f, 0.0f, Edge, Edge));

	// The name stands under the figure, between the actions.
	const float Middle = (Edge + LeftWidth + Width - Edge - RightWidth) * 0.5f;
	WantedFigureFraction = Middle / Width;
	if (bFirst)
	{
		FigureFraction = WantedFigureFraction;
	}
	static constexpr float WidestCentre = 400.0f;
	const float CentreStart = Edge + LeftWidth + GroupGap;
	const float CentreEnd = Width - Edge - RightWidth - GroupGap;
	const float CentreWidth = FMath::Clamp(CentreEnd - CentreStart, 160.0f, WidestCentre);
	const float CentreLeft = FMath::Clamp(Middle - CentreWidth * 0.5f, CentreStart, FMath::Max(CentreStart,
		CentreEnd - CentreWidth));
	Place(*CentreBox, FMargin(CentreLeft, 0.0f, 0.0f, Edge));
	CentreBox->SetWidthOverride(CentreWidth);
	const float ControlsRoom = CentreWidth - CreateViewBarPadding * 2.0f;
	ControlsFit->SetUserSpecifiedScale(ControlsWidth > ControlsRoom ? ControlsRoom / ControlsWidth : 1.0f);

	// Under the towns, in the room they leave; on a small screen they scroll over the least of it.
	static constexpr float SmallestMap = 140.0f;
	const float HeadingRoom = static_cast<float>(LeftHeading->GetDesiredSize().Y) + HeadingGap;
	const float PanelRoom = static_cast<float>(ViewSize.Y) - PanelTop - PanelBottom - PanelPadding * 2.0f;
	MapEdge = FMath::Clamp(PanelRoom - HeadingRoom - GroupGap - TownsHeight, SmallestMap, LeftWidth - PanelPadding * 2.0f);
	return true;
}

bool UAcCharacterCreateStage::IsOverPanels(const FVector2D& ScreenPosition) const
{
	for (const USizeBox* Panel : {LeftPanel.Get(), RightPanel.Get()})
	{
		if (Panel->GetVisibility() != ESlateVisibility::Collapsed &&
			Panel->GetCachedGeometry().IsUnderLocation(ScreenPosition))
		{
			return true;
		}
	}
	return false;
}

bool UAcCharacterCreateStage::HasFocus() const
{
	return Layer->HasFocusedDescendants();
}

FString UAcCharacterCreateStage::GetFocusedName() const
{
	for (const UAcCharacterCreateChoices* List : {Heritages.Get(), Professions.Get(), Towns.Get()})
	{
		for (const UAcCharacterCreateChoiceButton* Row : List->GetRows())
		{
			if (Row->HasKeyboardFocus())
			{
				return Row->GetName();
			}
		}
	}
	for (int32 Index = 0; Index < Genders->GetTabCount(); ++Index)
	{
		const UButton* Tab = Genders->GetTabButton(Index);
		if (Tab && Tab->HasKeyboardFocus())
		{
			return Genders->GetName() + AcUiKitChrome::NameSeparator + Tab->GetName();
		}
	}
	for (const UAcUiButton* Button : {Back.Get(), Next.Get()})
	{
		if (Button->HasKeyboardFocus())
		{
			return Button->GetName();
		}
	}
	return FString();
}

void UAcCharacterCreateStage::ApplyTheme(UScrollBox& Rows)
{
	for (UScrollBox* Scroll : {ChoiceScroll.Get(), LeftFactsScroll.Get(), RightLoreScroll.Get(), ClothingScroll.Get(),
		RightFactsScroll.Get(), SkillDetail.Get(), &Rows})
	{
		if (Scroll)
		{
			AcCharacterScreenStyle::StyleScroll(*Scroll);
		}
	}
}

void UAcCharacterCreateStage::Tick(float DeltaSeconds)
{
	using namespace AcCharacterScreenStyle;
	for (UAcUiButton* Button : Primaries)
	{
		Button->SetLuminous(true, UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
	}
	Presence.Tick(DeltaSeconds);
	const float Share = Presence.GetInterfaceShare();
	if (FadeEdges(*Layer, EdgesShown, Share))
	{
		ColumnEdgesShown = -1.0f;
	}
	Change = FMath::Min(1.0f, Change + DeltaSeconds / InterfaceFadeSeconds);
	Presence.Apply(*Layer, *Shade);
	// A step's panels are there at once, and settle.
	const float Settled = CreateEaseOut(Change);
	const float ColumnShare = FMath::Lerp(0.25f, 1.0f, Settled);
	const float ColumnEdgesBefore = ColumnEdgesShown;
	for (UVerticalBox* Column : {LeftColumn.Get(), RightColumn.Get()})
	{
		ColumnEdgesShown = ColumnEdgesBefore;
		FadeEdges(*Column, ColumnEdgesShown, Share * ColumnShare);
		Column->SetRenderOpacity(ColumnShare);
		Column->SetRenderTranslation(FVector2D(0.0, (1.0 - Settled) * 6.0));
	}
	FigureFraction = FMath::FInterpTo(FigureFraction, WantedFigureFraction, DeltaSeconds, CreateFigureSpeed);
}

#undef LOCTEXT_NAMESPACE
