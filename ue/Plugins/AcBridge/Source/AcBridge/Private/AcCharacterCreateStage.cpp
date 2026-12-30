#include "AcCharacterCreateStage.h"

#include "AcCharacterCreateChoices.h"
#include "AcCharacterCreateGear.h"
#include "AcCharacterCreateRail.h"
#include "AcCharacterCreateViewIcon.h"
#include "AcCharacterFigureTurn.h"
#include "AcCharacterScreenLoading.h"
#include "AcCharacterScreenScrim.h"
#include "AcCharacterScreenStyle.h"
#include "AcPreWorldScreenInternal.h"
#include "AcPadRow.h"
#include "AcTextStyle.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiButtonPrompt.h"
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
#include "Components/SizeBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Input/SEditableText.h"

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

/** The words about one skill take at least this much of the panel, before Text Scale, so what is under them mostly stays
 *  put from skill to skill; and never more than this share. */
static constexpr float SkillWordsHeight = 230.0f;
static constexpr float SkillWordsShare = 0.5f;

/** The summary's name as its title: the widest its field gets, and the line under it. */
static constexpr float NameTitleWidth = 480.0f;
static constexpr float NameTitleRuleWidth = 400.0f;
/** The shade behind the name on the summary, whose gold is as light as snow. It is soft far past its box, so that is held
 *  inside the words': the feet above stay in the light. */
static constexpr float NameShadeStrength = 0.6f;
/** The name's frame is this much wider than the room for its letters. */
static constexpr float NameRoomSides = 24.0f;
static constexpr float NamePencilSize = 18.0f;
static const FMargin NameShadeInset(60.0f, 44.0f, 60.0f, 16.0f);
/** The least the words that ask for a name shrink to, in a field too narrow for them. */
static constexpr int32 SmallestNameSize = 12;
/** The widest the words under the figure get; more on the summary, which has no left panel. */
static constexpr float WidestCentre = 400.0f;
static constexpr float WidestSummary = 720.0f;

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

	Loading = NewObject<UAcCharacterScreenLoading>(this);
	Loading->Build(InTree, *Layer, TEXT("PreWorldCreate"));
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
	// Over the whole panel: seen through instead, the rings of its chosen colors would shine into them.
	UBorder* const Veil = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Name + TEXT("Veil")));
	Veil->SetVisibility(ESlateVisibility::HitTestInvisible);
	Veil->SetRenderOpacity(0.0f);
	(bLeft ? LeftVeil : RightVeil) = Veil;
	UOverlay* const Veiled = Tree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), FName(Name + TEXT("Veiled")));
	for (UBorder* const Layered : {Panel, Veil})
	{
		UOverlaySlot* const LayeredSlot = Veiled->AddChildToOverlay(Layered);
		LayeredSlot->SetHorizontalAlignment(HAlign_Fill);
		LayeredSlot->SetVerticalAlignment(VAlign_Fill);
	}
	if (bLeft)
	{
		LeftBorder = Panel;
		Box->SetContent(Veiled);
	}
	else
	{
		// The gear keeps its height under the panel, which gives way when there is too little.
		RightBorder = Panel;
		UVerticalBox* Stack = MakeBox(TEXT("Stack"));
		RightFrame = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("Frame")));
		RightFrame->SetContent(Veiled);
		Stack->AddChildToVerticalBox(RightFrame)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		BuildSkillFacts(*Stack);
		Gear = NewObject<UAcCharacterCreateGear>(this);
		Gear->Build(*Tree, *Stack);
		Unspent = NewObject<UAcCharacterCreateUnspent>(this);
		Unspent->Build(*Tree, *Stack);
		Box->SetContent(Stack);
	}
	UVerticalBox* Column = MakeBox(TEXT("Column"));
	Panel->SetContent(Column);
	UTextBlock* Note = nullptr;
	UVerticalBox* Heading = AcCharacterScreenStyle::MakeHeading(*Tree, FName(Name + TEXT("Heading")), FText(), Note);
	Column->AddChildToVerticalBox(Heading)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, HeadingGap));
	UTextBlock* Title = CastChecked<UTextBlock>(Note->GetParent()->GetChildAt(0));
	// At the line's end, so that nothing moves for it.
	UAcUiButtonPrompt* const Trigger = Tree->ConstructWidget<UAcUiButtonPrompt>(UAcUiButtonPrompt::StaticClass(),
		FName(Name + TEXT("Trigger")));
	Trigger->SetKeys(bLeft ? EKeys::Gamepad_LeftTrigger : EKeys::Gamepad_RightTrigger, FText::GetEmpty());
	Trigger->SetVisibility(ESlateVisibility::Collapsed);
	CastChecked<UHorizontalBox>(Note->GetParent())->AddChildToHorizontalBox(Trigger)->SetVerticalAlignment(VAlign_Center);
	(bLeft ? LeftTrigger : RightTrigger) = Trigger;
	if (bLeft)
	{
		LeftColumn = Column;
		LeftHeading = Heading;
		LeftTitle = Title;
		Genders = Tree->ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("CreationGenders"));
		Genders->SetShellFocusable(true);
		Genders->SetStyle(EAcUiTabStripStyle::Segmented);
		Genders->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		GenderRow = Tree->ConstructWidget<UAcPadRow>(UAcPadRow::StaticClass(), TEXT("CreationGendersPadRow"));
		GenderRow->SetContent(Genders);
		Column->AddChildToVerticalBox(GenderRow)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 10.0f));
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
		UVerticalBox* Words = MakeBox(TEXT("SkillWords"));
		Skills = NewObject<UAcCharacterCreateSkills>(this);
		Skills->Build(*Tree);
		Skills->BuildWords(*Words);
		SkillWordsScroll = AddScroll(*Column, TEXT("PreWorldCreateSkillWordsScroll"), *Words);
	}
	UOverlaySlot* BoxSlot = Frame.AddChildToOverlay(Box);
	BoxSlot->SetHorizontalAlignment(bLeft ? HAlign_Left : HAlign_Right);
	BoxSlot->SetVerticalAlignment(VAlign_Top);
	return Box;
}

void UAcCharacterCreateStage::BuildSkillFacts(UVerticalBox& Stack)
{
	using namespace AcCharacterScreenStyle;
	const auto MakeBox = [this](const TCHAR* Name)
	{
		return Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), Name);
	};
	SkillFactsPanel = MakePanel(*Tree, TEXT("PreWorldCreateSkillsPanel"));
	UVerticalBoxSlot* PanelSlot = Stack.AddChildToVerticalBox(SkillFactsPanel);
	PanelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	PanelSlot->SetPadding(FMargin(0.0f, GroupGap, 0.0f, 0.0f));
	UVerticalBox* Column = MakeBox(TEXT("PreWorldCreateSkillsColumn"));
	SkillFactsPanel->SetContent(Column);
	UTextBlock* Unused = nullptr;
	Column->AddChildToVerticalBox(MakeHeading(*Tree, TEXT("PreWorldCreateSkillsHeading"),
		LOCTEXT("CreateYourSkills", "Your Skills"), Unused))->SetPadding(FMargin(0.0f, 0.0f, 0.0f, HeadingGap));
	UVerticalBox* Content = MakeBox(TEXT("PreWorldCreateSkillsContent"));
	SkillFactsBox = MakeBox(TEXT("PreWorldCreateYourSkills"));
	Content->AddChildToVerticalBox(SkillFactsBox);
	EverybodysHeading = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateEverybodysHeading"),
		LOCTEXT("CreateEverybodysSkills", "Everyone has these"), EAcCreateRole::Body, BodySize);
	AcTextStyle::RegisterTextColor(EverybodysHeading, AcTextStyle::EAcPaletteRole::Accent);
	Content->AddChildToVerticalBox(EverybodysHeading)->SetPadding(FMargin(0.0f, GroupGap, 0.0f, 4.0f));
	EverybodysSkills = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateEverybodysSkills"), FText(), EAcCreateRole::Body,
		CaptionSize);
	EverybodysSkills->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(EverybodysSkills, AcTextStyle::EAcPaletteRole::TextMuted);
	Content->AddChildToVerticalBox(EverybodysSkills);
	SkillFactsScroll = AddScroll(*Column, TEXT("PreWorldCreateYourSkillsScroll"), *Content);
}

void UAcCharacterCreateStage::ShowSkill(const FText& Name, const FAcCharacterCreateSkillWords& Words)
{
	if (!RightTitle->GetText().EqualTo(Name))
	{
		RightTitle->SetText(Name);
		SkillWordsScroll->ScrollToStart();
	}
	CreateSetShown(*RightHeading, !Name.IsEmpty(), ESlateVisibility::HitTestInvisible);
	Skills->ShowWords(Words);
}

void UAcCharacterCreateStage::BuildBottom(UOverlay& Frame)
{
	// Under the buttons: the shade behind the name is wider than its words.
	CentreBox = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateCentre"));
	CentreColumn = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateCentreColumn"));
	CentreBox->SetContent(CentreColumn);
	UOverlaySlot* CentreSlot = Frame.AddChildToOverlay(CentreBox);
	CentreSlot->SetHorizontalAlignment(HAlign_Left);
	CentreSlot->SetVerticalAlignment(VAlign_Bottom);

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
	ViewBar = AcCharacterScreenStyle::MakePanel(*Tree, TEXT("PreWorldCreateViewBar"));
	ViewBar->SetPadding(FMargin(CreateViewBarPadding, 2.0f));
	ViewBar->SetContent(ControlsFit);
	ViewBarRow = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateViewBarRow"));
	CastChecked<USizeBoxSlot>(ViewBarRow->SetContent(ViewBar))->SetVerticalAlignment(VAlign_Bottom);
	ViewBarAbove = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateViewBarAbove"));
	ViewBarBelow = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateViewBarBelow"));
	CentreColumn->AddChildToVerticalBox(ViewBarAbove);
	ViewBarAbove->AddChildToVerticalBox(ViewBarRow)->SetHorizontalAlignment(HAlign_Center);
	StatusText = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateStatus"), FText(), EAcCreateRole::Body,
		AcCharacterScreenStyle::BodySize);
	StatusText->SetJustification(ETextJustify::Center);
	StatusText->SetAutoWrapText(true);
	AcCharacterScreenStyle::ShadeOverScene(*StatusText);
	ViewBarAbove->AddChildToVerticalBox(StatusText)->SetPadding(
		FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	NameField = &Name;
	NameFrame = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateNameBox"));
	NameFrame->SetMinDesiredHeight(CreateActionHeight);
	UOverlay* NameLine = Tree->ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("PreWorldCreateNameLine"));
	NameFrame->SetContent(NameLine);
	UOverlaySlot* NamePlace = NameLine->AddChildToOverlay(&Name);
	NamePlace->SetHorizontalAlignment(HAlign_Fill);
	NamePlace->SetVerticalAlignment(VAlign_Fill);
	UAcCharacterCreateViewIcon* Pencil = Tree->ConstructWidget<UAcCharacterCreateViewIcon>(
		UAcCharacterCreateViewIcon::StaticClass(), TEXT("PreWorldCreateNamePencil"));
	Pencil->Configure(EAcCharacterCreateViewIcon::Write, NamePencilSize);
	NamePencil = Pencil;
	NameLine->AddChildToOverlay(Pencil)->SetVerticalAlignment(VAlign_Center);
	Name.SetJustification(ETextJustify::Center);
	UVerticalBox* Block = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateNameBlock"));
	UOverlay* Shaded = CastChecked<UOverlay>(AcCharacterScreenStyle::ShadeBehind(
		*Tree, *Block, NameShadeStrength, EAcCharacterScreenEdge::Pool));
	CentreColumn->AddChildToVerticalBox(Shaded);
	CastChecked<UOverlaySlot>(Block->Slot)->SetHorizontalAlignment(HAlign_Fill);
	NameShade = Shaded->GetChildAt(0);
	CastChecked<UOverlaySlot>(NameShade->Slot)->SetPadding(NameShadeInset);
	Block->AddChildToVerticalBox(NameFrame)->SetHorizontalAlignment(HAlign_Center);

	UBorder* Rule = Tree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PreWorldCreateNameRule"));
	Rule->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterBrushColor(Rule, AcTextStyle::EAcPaletteRole::Accent, 0.45f);
	USizeBox* RuleSize = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateNameRuleSize"));
	RuleSize->SetHeightOverride(1.0f);
	RuleSize->SetWidthOverride(NameTitleRuleWidth);
	Rule->SetContent(RuleSize);
	NameRule = Rule;
	Block->AddChildToVerticalBox(Rule)->SetHorizontalAlignment(HAlign_Center);
	const auto AddWords = [this, Block](const TCHAR* WordsName, int32 Size, AcTextStyle::EAcPaletteRole Role)
	{
		UTextBlock* Words = AcTextStyle::MakeText(Tree, WordsName, FText(), EAcCreateRole::Body, Size);
		Words->SetJustification(ETextJustify::Center);
		Words->SetAutoWrapText(true);
		AcTextStyle::RegisterTextColor(Words, Role);
		AcCharacterScreenStyle::ShadeOverScene(*Words);
		Block->AddChildToVerticalBox(Words)->SetPadding(FMargin(0.0f, AcCharacterScreenStyle::RowGap, 0.0f, 0.0f));
		return Words;
	};
	WhoText = AddWords(TEXT("PreWorldCreateWho"), AcCharacterScreenStyle::RowNameSize, AcTextStyle::EAcPaletteRole::Text);
	KnownText = AddWords(TEXT("PreWorldCreateKnown"), AcCharacterScreenStyle::BodySize,
		AcTextStyle::EAcPaletteRole::TextMuted);
	CentreColumn->AddChildToVerticalBox(ViewBarBelow);
	StyleName(false);
}

/** The text inside a text box, whose hint the box itself has no way to set the strength of. */
static SEditableText* FindEditableText(SWidget& Within)
{
	static const FName TextType(TEXT("SEditableText"));
	if (Within.GetType() == TextType)
	{
		return static_cast<SEditableText*>(&Within);
	}
	FChildren* Children = Within.GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (SEditableText* Found = FindEditableText(*Children->GetChildAt(Index)))
		{
			return Found;
		}
	}
	return nullptr;
}

void UAcCharacterCreateStage::StyleName(bool bAgain)
{
	using namespace AcCharacterScreenStyle;
	const bool bTitle = Step == EAcCharacterCreateStep::Summary;
	const bool bEmpty = NameField->GetText().IsEmpty();
	const FText Hint = bTitle ? LOCTEXT("CreateNameHint", "Name your character") : LOCTEXT("CreateNameLabel", "Name");
	const bool bBare = bTitle && !bEmpty;
	// What asks for a name is quieter than a name.
	int32 Size = !bTitle ? RowNameSize : bEmpty ? HeadingSize : AcCharacterScreenStyle::NameSize;
	float TitleHeight = 0.0f;
	/** Beside what asks for a name, so that it stands in the middle. */
	float HintSide = 0.0f;
	if (FSlateApplication::IsInitialized())
	{
		FSlateFontMeasure& Measure = *FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const auto FontOf = [](int32 At)
		{
			return AcTextStyle::Font(EAcCreateRole::Identity, AcTextStyle::EAcTextSurface::Shell, At);
		};
		TitleHeight = static_cast<float>(Measure.GetMaxCharacterHeight(FontOf(AcCharacterScreenStyle::NameSize)));
		if (NameRoom > 0.0f)
		{
			// A long name is set smaller on the summary, so that all of it shows; what asks for one, on every step.
			const FText Shown = bBare ? NameField->GetText() : Hint;
			const float Width = static_cast<float>(Measure.Measure(Shown, FontOf(Size)).X);
			const int32 Smallest = bBare ? RowNameSize : SmallestNameSize;
			Size = Width > NameRoom ? FMath::Max(Smallest, FMath::FloorToInt32(Size * NameRoom / Width)) : Size;
			HintSide = FMath::Max(0.0f, (NameRoom - static_cast<float>(Measure.Measure(Shown, FontOf(Size)).X)) * 0.5f);
		}
	}

	const bool bFocused = NameField->HasKeyboardFocus();
	const bool bHovered = NameField->IsHovered();
	if (!bAgain && bTitle == bNameIsTitle && bBare == bNameIsBare && bFocused == bNameIsFocused &&
		bHovered == bNameIsHovered && Size == NameSize &&
		FMath::IsNearlyEqual(HintSide, NameHintSide, 0.5f))
	{
		return;
	}
	bNameIsTitle = bTitle;
	bNameIsBare = bBare;
	bNameIsFocused = bFocused;
	bNameIsHovered = bHovered;
	NameHintSide = HintSide;
	CreateSetShown(*NameRule, bTitle, ESlateVisibility::HitTestInvisible);
	// The line a name is written on: bright under the pointer and while it is typed on, a quiet rule under a name.
	const bool bOpen = bEmpty || bFocused || bHovered;
	AcTextStyle::RegisterBrushColor(NameRule, AcTextStyle::EAcPaletteRole::Accent,
		bFocused || bHovered ? 1.0f : bEmpty ? 0.8f : 0.45f);
	CastChecked<USizeBox>(NameRule->GetContent())->SetWidthOverride(bOpen ? NameRoom + NameRoomSides
		: FMath::Min(NameRoom + NameRoomSides, NameTitleRuleWidth * AcUiPresentation::GetTextScale()));
	static constexpr float PencilRoom = NamePencilSize + 6.0f;
	CreateSetShown(*NamePencil, bTitle && bEmpty && HintSide >= PencilRoom, ESlateVisibility::HitTestInvisible);
	NamePencil->SetRenderOpacity(bFocused || bHovered ? 1.0f : 0.7f);
	CastChecked<UOverlaySlot>(NamePencil->Slot)->SetPadding(
		FMargin(FMath::Max(8.0f, HintSide - PencilRoom), 0.0f, 0.0f, 0.0f));
	CreateSetShown(*NameShade, bTitle, ESlateVisibility::HitTestInvisible);
	NameField->SetHintText(Hint);
	NameSize = Size;
	// The cursor waits before what asks for a name, not in the middle of its words.
	NameField->SetJustification(bTitle && bEmpty ? ETextJustify::Left : ETextJustify::Center);
	// The first letter moves nothing under the name.
	const float Height = bTitle ? FMath::Max(CreateActionHeight, TitleHeight) : CreateActionHeight;
	NameFrame->SetMinDesiredHeight(Height);
	if (const TSharedPtr<SWidget> Box = NameField->GetCachedWidget())
	{
		if (SEditableText* Text = FindEditableText(*Box))
		{
			static constexpr float HintOpacity = 0.35f;
			static constexpr float AskingOpacity = 0.6f;
			static constexpr float HighContrastOpacity = 0.85f;
			Text->SetHintTextOpacity(AcUiPresentation::IsHighContrast() ? HighContrastOpacity
				: bTitle ? AskingOpacity : HintOpacity);
		}
	}
	AcTextStyle::StyleTextBox(NameField);
	if (bTitle)
	{
		// The name itself stands straight on the scene. While it is still to write, a soft ground over the line shows where
		// to click: brighter under the pointer, dark while the field waits for its first letter.
		FEditableTextBoxStyle Style = NameField->GetWidgetStyle();
		const auto Ground = [&Style, bEmpty](AcTextStyle::EAcPaletteRole Role, float Opacity)
		{
			FSlateBrush Brush = Style.BackgroundImageNormal;
			Brush.TintColor = FSlateColor(AcTextStyle::Color(Role, Opacity));
			Brush.OutlineSettings.Width = 0.0f;
			Brush.OutlineSettings.CornerRadii = FVector4(4.0f, 4.0f, 0.0f, 0.0f);
			if (!bEmpty)
			{
				Brush.DrawAs = ESlateBrushDrawType::NoDrawType;
			}
			return Brush;
		};
		const FSlateBrush Rest = Ground(AcTextStyle::EAcPaletteRole::Text, 0.07f);
		Style.SetBackgroundImageNormal(Rest);
		Style.SetBackgroundImageReadOnly(Rest);
		Style.SetBackgroundImageHovered(Ground(AcTextStyle::EAcPaletteRole::Text, 0.15f));
		Style.SetBackgroundImageFocused(Ground(AcTextStyle::EAcPaletteRole::Backdrop, 0.55f));
		const FLinearColor Ink = bEmpty ? AcTextStyle::Text() : AcTextStyle::Accent();
		Style.TextStyle.SetColorAndOpacity(FSlateColor(Ink));
		Style.TextStyle.SetShadowOffset(FVector2D(0.0, 1.5));
		Style.TextStyle.SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.75f));
		Style.SetPadding(FMargin(8.0f + (bEmpty ? HintSide : 0.0f), 0.0f, 8.0f, 0.0f));
		NameField->SetWidgetStyle(Style);
		NameField->SetForegroundColor(Ink);
	}
	AcTextStyle::RegisterControlFont(NameField, EAcCreateRole::Identity, AcTextStyle::EAcTextSurface::Shell, Size);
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
		AcTextStyle::RegisterTextColor(Value, AcTextStyle::EAcPaletteRole::Text);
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
	Loading->Say(View.OnTheWay);
	const bool bSkills = Step == EStep::Skills;
	if (!bSkills)
	{
		// The skill the player is on names the panel itself (ShowSkill).
		RightTitle->SetText(View.RightTitle);
		CreateSetShown(*RightHeading, !View.RightTitle.IsEmpty(), ESlateVisibility::HitTestInvisible);
	}
	CreateSetShown(*LeftHeading, !View.LeftTitle.IsEmpty(), ESlateVisibility::HitTestInvisible);
	CreateSetShown(*GenderRow, Step == EStep::Heritage);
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
	CreateSetShown(*SkillWordsScroll, bSkills, ESlateVisibility::Visible);
	CreateSetShown(*SkillFactsPanel, bSkills);
	ShowFacts(*SkillFactsBox, SkillFactLines, View.SkillFacts);
	EverybodysSkills->SetText(View.EverybodysSkills);
	for (UWidget* Line : {static_cast<UWidget*>(EverybodysHeading), static_cast<UWidget*>(EverybodysSkills)})
	{
		CreateSetShown(*Line, !View.EverybodysSkills.IsEmpty(), ESlateVisibility::HitTestInvisible);
	}
	// Two panels share the side: the words take what they need, the list under them the rest.
	CastChecked<UVerticalBoxSlot>(RightFrame->Slot)->SetSize(
		FSlateChildSize(bSkills ? ESlateSizeRule::Automatic : ESlateSizeRule::Fill));
	const bool bSummary = Step == EStep::Summary;
	CreateSetShown(*LeftPanel, !bSummary);
	CreateSetShown(*RightPanel, View.bRightPanel);
	CreateSetShown(*RightFrame, !bSummary);
	Gear->Show(View.Gear);
	Unspent->Show(View.UnspentPoints, View.UnspentCredits);

	WhoText->SetText(View.Who);
	KnownText->SetText(View.Known);
	CreateSetShown(*WhoText, !View.Who.IsEmpty(), ESlateVisibility::HitTestInvisible);
	CreateSetShown(*KnownText, !View.Known.IsEmpty(), ESlateVisibility::HitTestInvisible);
	UVerticalBox* const BarPlace = bSummary ? ViewBarBelow : ViewBarAbove;
	if (ViewBarRow->GetParent() != BarPlace)
	{
		// What the player waits for or got wrong is said beside the name: over it, or under the summary's words.
		if (bSummary)
		{
			BarPlace->AddChildToVerticalBox(StatusText)->SetPadding(FMargin(0.0f, AcCharacterScreenStyle::RowGap, 0.0f, 0.0f));
		}
		BarPlace->AddChildToVerticalBox(ViewBarRow)->SetHorizontalAlignment(HAlign_Center);
		if (!bSummary)
		{
			BarPlace->AddChildToVerticalBox(StatusText)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
		}
	}
	CastChecked<UVerticalBoxSlot>(ViewBarRow->Slot)->SetPadding(bSummary
		? FMargin(0.0f, AcCharacterScreenStyle::GroupGap, 0.0f, 0.0f)
		: FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	StyleName(false);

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
	if (NameField->HasKeyboardFocus() != bNameIsFocused || NameField->IsHovered() != bNameIsHovered)
	{
		StyleName(false);
	}
	const float PanelWidth = AcCharacterScreenStyle::PanelWidthFor(ViewSize);
	const float StepsHeight = static_cast<float>(StepsColumn->GetDesiredSize().Y);
	// Its text measures a little differently once scaled, so a small change in it is the scale's own and refits nothing.
	const float ControlsWidth = static_cast<float>(ControlsFit->GetContent()->GetDesiredSize().X);
	const float TownsHeight = static_cast<float>(TownBox->GetDesiredSize().Y);
	const bool bRight = RightPanel->GetVisibility() != ESlateVisibility::Collapsed;
	Gear->Fit(RightRoom - static_cast<float>(RightBorder->GetDesiredSize().Y));
	if (ViewSize.X <= 1.0 || (ViewSize.Equals(FittedView, 0.5) && FMath::IsNearlyEqual(StepsHeight, FittedSteps, 0.5f) &&
		FMath::IsNearlyEqual(PanelWidth, FittedPanelWidth) &&
		FMath::IsNearlyEqual(ControlsWidth, FittedControls, 0.04f * FMath::Abs(FittedControls)) && Step == FittedStep &&
		bRight == bFittedRight && FMath::IsNearlyEqual(TownsHeight, FittedTowns, 0.5f)))
	{
		return false;
	}
	const bool bFirst = FittedView.IsZero();
	FittedView = ViewSize;
	FittedSteps = StepsHeight;
	FittedPanelWidth = PanelWidth;
	FittedControls = ControlsWidth;
	FittedStep = Step;
	bFittedRight = bRight;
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
	if (Step == EAcCharacterCreateStep::Skills)
	{
		const float Most = RightRoom * SkillWordsShare;
		RightFrame->SetMaxDesiredHeight(Most);
		RightFrame->SetMinDesiredHeight(FMath::Min(Most, SkillWordsHeight * AcUiPresentation::GetTextScale()));
	}
	else
	{
		RightFrame->ClearMaxDesiredHeight();
		RightFrame->ClearMinDesiredHeight();
	}
	// The scroll bar's own room is taken off, whether or not it shows.
	static constexpr float ScrollRoom = 14.0f;
	Skills->Fit(LeftWidth - PanelPadding * 2.0f - ScrollRoom);
	LeftPanel->SetWidthOverride(LeftWidth);
	RightPanel->SetWidthOverride(RightWidth);
	Place(*LeftPanel, FMargin(Edge, PanelTop, 0.0f, PanelBottom));
	Place(*RightPanel, FMargin(0.0f, PanelTop, Edge, PanelBottom));
	LeftActions->SetWidthOverride(PanelWidth);
	RightActions->SetWidthOverride(PanelWidth);
	Place(*LeftActions, FMargin(Edge, 0.0f, 0.0f, Edge));
	Place(*RightActions, FMargin(0.0f, 0.0f, Edge, Edge));

	// The name stands under the figure, between the actions.
	const bool bSummary = Step == EAcCharacterCreateStep::Summary;
	float CentreStart = Edge + LeftWidth + GroupGap;
	float CentreEnd = Width - Edge - RightWidth - GroupGap;
	// The summary has no left panel: where there is little room between the actions, its words stand over them, and only
	// the view's controls between them.
	const bool bOverActions = bSummary && CentreEnd - CentreStart < WidestSummary;
	if (bOverActions)
	{
		CentreStart = Edge;
		CentreEnd = bRight ? CentreEnd : Width - Edge;
	}
	ViewBarRow->SetMinDesiredHeight(bOverActions ? CreateActionHeight : 0.0f);
	const float Middle = bOverActions ? (CentreStart + CentreEnd) * 0.5f
		: (Edge + LeftWidth + Width - Edge - RightWidth) * 0.5f;
	WantedFigureFraction = Middle / Width;
	if (bFirst)
	{
		FigureFraction = WantedFigureFraction;
	}
	const float CentreWidth = FMath::Clamp(CentreEnd - CentreStart, 160.0f, bSummary ? WidestSummary : WidestCentre);
	const float CentreLeft = FMath::Clamp(Middle - CentreWidth * 0.5f, CentreStart, FMath::Max(CentreStart,
		CentreEnd - CentreWidth));
	Place(*CentreBox, FMargin(CentreLeft, 0.0f, 0.0f, Edge));
	CentreBox->SetWidthOverride(CentreWidth);
	Loading->Fit(CentreLeft, CentreWidth);
	const float NameWidth = bSummary ? FMath::Min(CentreWidth, NameTitleWidth * AcUiPresentation::GetTextScale()) : CentreWidth;
	NameFrame->SetWidthOverride(NameWidth);
	NameRoom = NameWidth - NameRoomSides;
	StyleName(false);
	const float ControlsRoom = FMath::Min(CentreWidth, bOverActions ? Width - (Edge + PanelWidth + GroupGap) * 2.0f : CentreWidth)
		- CreateViewBarPadding * 2.0f;
	ControlsFit->SetUserSpecifiedScale(ControlsWidth > ControlsRoom ? ControlsRoom / ControlsWidth : 1.0f);

	// Under the towns, in the room they leave; on a small screen they scroll over the least of it.
	static constexpr float SmallestMap = 140.0f;
	const float HeadingRoom = static_cast<float>(LeftHeading->GetDesiredSize().Y) + HeadingGap;
	const float PanelRoom = static_cast<float>(ViewSize.Y) - PanelTop - PanelBottom - PanelPadding * 2.0f;
	MapEdge = FMath::Clamp(PanelRoom - HeadingRoom - GroupGap - TownsHeight, SmallestMap, LeftWidth - PanelPadding * 2.0f);
	return true;
}

float UAcCharacterCreateStage::GetHeadCover() const
{
	return FittedView.Y <= 1.0 ? 0.0f : AcCharacterScreenStyle::HeadClear +
		(CastChecked<UOverlaySlot>(StepsColumn->Slot)->GetPadding().Top + FittedSteps) / static_cast<float>(FittedView.Y);
}

float UAcCharacterCreateStage::GetFootCover() const
{
	/** The name and the view's controls, on every step but the last. */
	static constexpr float UsualCover = 0.17f;
	if (Step != EAcCharacterCreateStep::Summary || FittedView.Y <= 1.0)
	{
		return UsualCover;
	}
	// A line that comes and goes moves nobody.
	const double Status = StatusText->GetVisibility() == ESlateVisibility::Collapsed ? 0.0
		: StatusText->GetDesiredSize().Y + AcCharacterScreenStyle::RowGap;
	const double Words = CentreBox->GetDesiredSize().Y - Status + AcCharacterScreenStyle::GroupGap +
		CastChecked<UOverlaySlot>(CentreBox->Slot)->GetPadding().Bottom;
	return FMath::Max(UsualCover, static_cast<float>(Words / FittedView.Y));
}

bool UAcCharacterCreateStage::IsOverPanels(const FVector2D& ScreenPosition) const
{
	return FAcCharacterFigureTurn::IsOverAny({LeftPanel.Get(), RightPanel.Get()}, ScreenPosition);
}

bool UAcCharacterCreateStage::HasFocus() const
{
	return Layer->HasFocusedDescendants();
}

int32 UAcCharacterCreateStage::FindFocusedPanel() const
{
	return LeftPanel->HasFocusedDescendants() ? -1 : RightPanel->HasFocusedDescendants() ? 1 : 0;
}

FText UAcCharacterCreateStage::GetPanelTitle(bool bRight) const
{
	return (bRight ? RightTitle : LeftTitle)->GetText();
}

void UAcCharacterCreateStage::ShowPadPanels(bool bShow)
{
	const int32 Panel = bShow ? FindFocusedPanel() : 0;
	if (bShow == bPadPanels && Panel == PadPanel)
	{
		return;
	}
	bPadPanels = bShow;
	PadPanel = Panel;
	for (UAcUiButtonPrompt* const Trigger : {LeftTrigger.Get(), RightTrigger.Get()})
	{
		CreateSetShown(*Trigger, bShow, ESlateVisibility::HitTestInvisible);
	}
	PaintPanelEdges();
}

void UAcCharacterCreateStage::PaintPanelEdges()
{
	AcCharacterScreenStyle::PaintPanel(*LeftBorder, PadPanel < 0);
	AcCharacterScreenStyle::PaintPanel(*RightBorder, PadPanel > 0);
	AcCharacterScreenStyle::PaintVeil(*LeftVeil);
	AcCharacterScreenStyle::PaintVeil(*RightVeil);
}

bool UAcCharacterCreateStage::HasFocusInMovedParts() const
{
	return RowsColumn->HasFocusedDescendants() || ViewBarRow->HasFocusedDescendants();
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
	if (GenderRow->HasKeyboardFocus())
	{
		return Genders->GetName();
	}
	for (int32 Index = 0; Index < Genders->GetTabCount(); ++Index)
	{
		const UButton* Tab = Genders->GetTabButton(Index);
		if (Tab && Tab->HasKeyboardFocus())
		{
			return Genders->GetName() + AcUiKitChrome::NameSeparator + Tab->GetName();
		}
	}
	for (const UAcUiButton* Button : {Back.Get(), Next.Get(), &Unspent->GetPointsButton(), &Unspent->GetCreditsButton()})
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
	PaintPanelEdges();
	if (NameField)
	{
		StyleName(true);
	}
	for (UScrollBox* Scroll : {ChoiceScroll.Get(), RightLoreScroll.Get(), ClothingScroll.Get(), SkillWordsScroll.Get(),
		SkillFactsScroll.Get(), &Rows})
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
	Loading->Tick(DeltaSeconds, static_cast<float>(CentreBox->GetDesiredSize().Y) +
		CastChecked<UOverlaySlot>(CentreBox->Slot)->GetPadding().Bottom,
		UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion());
	Change = FMath::Min(1.0f, Change + DeltaSeconds / InterfaceFadeSeconds);
	Presence.Apply(*Layer, *Shade);
	// A step's panels are there at once, and settle.
	const float Settled = CreateEaseOut(Change);
	const float ColumnShare = FMath::Lerp(0.25f, 1.0f, Settled);
	const float ColumnEdgesBefore = ColumnEdgesShown;
	// The panel the pad is not in stands back; in high contrast less, and its text stays well readable.
	static constexpr float QuietSpeed = 4.0f;
	const float Quiet = AcUiPresentation::IsHighContrast() ? 0.38f : 0.5f;
	const auto StandBack = [DeltaSeconds, Quiet](UBorder& Veil, bool bQuiet)
	{
		const float Now = Veil.GetRenderOpacity();
		const float Next = FMath::FInterpConstantTo(Now, bQuiet ? Quiet : 0.0f, DeltaSeconds, QuietSpeed);
		if (Next != Now)
		{
			Veil.SetRenderOpacity(Next);
		}
	};
	StandBack(*LeftVeil, PadPanel > 0);
	StandBack(*RightVeil, PadPanel < 0);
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
