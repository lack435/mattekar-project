#include "AcCharacterCreateUnspent.h"

#include "AcCharacterScreenStyle.h"
#include "AcPreWorldScreenInternal.h"
#include "AcTextStyle.h"
#include "Kit/AcUiButton.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

/** The strip along the panel's edge that says it wants the player's eye. */
static constexpr float UnspentStripWidth = 4.0f;
static constexpr float UnspentButtonWidth = 116.0f;
static constexpr float UnspentButtonHeight = 34.0f;
static constexpr float UnspentHeadingGap = 10.0f;

static void ShowUnspentPart(UWidget& Widget, bool bShown)
{
	const ESlateVisibility Wanted = bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (Widget.GetVisibility() != Wanted)
	{
		Widget.SetVisibility(Wanted);
	}
}

UAcCharacterCreateUnspent::FLine UAcCharacterCreateUnspent::BuildLine(
	UWidgetTree& Tree, UVerticalBox& Column, const TCHAR* Stem)
{
	using namespace AcCharacterScreenStyle;
	const FString Name(Stem);
	UVerticalBox* Box = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Name + TEXT("Line")));
	UHorizontalBox* Row = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name + TEXT("Row")));
	Box->AddChildToVerticalBox(Row);
	UTextBlock* Amount = AcTextStyle::MakeText(&Tree, FName(Name + TEXT("Amount")), FText(), AcTextStyle::EAcTextRole::Body,
		RowNameSize);
	Amount->SetAutoWrapText(true);
	UHorizontalBoxSlot* AmountSlot = Row->AddChildToHorizontalBox(Amount);
	AmountSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	AmountSlot->SetVerticalAlignment(VAlign_Center);
	AmountSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	UAcUiButton* Button = AcPreWorldScreenPrivate::MakeShellButton(Tree, FName(Name),
		LOCTEXT("CreateSpend", "Spend"), EAcUiButtonRole::Secondary);
	USizeBox* Frame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("Frame")));
	Frame->SetWidthOverride(UnspentButtonWidth);
	Frame->SetMinDesiredHeight(UnspentButtonHeight);
	Frame->SetContent(Button);
	Row->AddChildToHorizontalBox(Frame)->SetVerticalAlignment(VAlign_Center);
	UTextBlock* Says = AcTextStyle::MakeText(&Tree, FName(Name + TEXT("Says")), FText(), AcTextStyle::EAcTextRole::Body,
		CaptionSize);
	Says->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(Says, AcTextStyle::EAcPaletteRole::TextMuted);
	Box->AddChildToVerticalBox(Says)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
	Column.AddChildToVerticalBox(Box)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GroupGap));
	return {Box, Amount, Says, Button};
}

void UAcCharacterCreateUnspent::Build(UWidgetTree& Tree, UVerticalBox& Column)
{
	using namespace AcCharacterScreenStyle;
	UHorizontalBox* Frame = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("PreWorldCreateUnspentFrame"));
	Panel = Frame;
	UBorder* Strip = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("PreWorldCreateUnspentStrip"));
	Strip->SetPadding(FMargin(0.0f));
	AcTextStyle::RegisterBrushColor(Strip, AcTextStyle::EAcPaletteRole::Warning);
	USizeBox* StripWidth = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("PreWorldCreateUnspentStripWidth"));
	StripWidth->SetWidthOverride(UnspentStripWidth);
	Strip->SetContent(StripWidth);
	Frame->AddChildToHorizontalBox(Strip);
	UBorder* Body = MakePanel(Tree, TEXT("PreWorldCreateUnspentPanel"));
	Frame->AddChildToHorizontalBox(Body)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	Column.AddChildToVerticalBox(Frame);

	UVerticalBox* Content = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateUnspent"));
	Body->SetContent(Content);
	UTextBlock* Note = nullptr;
	UVerticalBox* Heading = MakeHeading(Tree, TEXT("PreWorldCreateUnspentHeading"),
		LOCTEXT("CreateUnspent", "Not Spent Yet"), Note);
	AcTextStyle::RegisterTextColor(CastChecked<UTextBlock>(Note->GetParent()->GetChildAt(0)),
		AcTextStyle::EAcPaletteRole::Warning);
	Content->AddChildToVerticalBox(Heading)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, UnspentHeadingGap));
	Points = BuildLine(Tree, *Content, TEXT("CreationSpendPoints"));
	Points.Button->OnClicked.AddUniqueDynamic(this, &UAcCharacterCreateUnspent::HandleSpendPoints);
	Credits = BuildLine(Tree, *Content, TEXT("CreationSpendCredits"));
	Credits.Button->OnClicked.AddUniqueDynamic(this, &UAcCharacterCreateUnspent::HandleSpendCredits);
	UTextBlock* Still = AcTextStyle::MakeText(&Tree, TEXT("PreWorldCreateUnspentStill"),
		LOCTEXT("CreateUnspentStill", "You can still create the character."), AcTextStyle::EAcTextRole::Body, CaptionSize);
	Still->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(Still, AcTextStyle::EAcPaletteRole::TextMuted);
	Content->AddChildToVerticalBox(Still);
	ShowUnspentPart(*Panel, false);
}

void UAcCharacterCreateUnspent::Show(int32 InPoints, int32 InCredits)
{
	if (InPoints > 0)
	{
		Points.Amount->SetText(FText::Format(
			LOCTEXT("CreateUnspentPoints", "{0} attribute {0}|plural(one=point,other=points)"), InPoints));
		Points.Says->SetText(InPoints == 1 ? LOCTEXT("CreateUnspentPointSay", "Spend it now. It is lost once you create.")
			: LOCTEXT("CreateUnspentPointsSay", "Spend them now. They are lost once you create."));
	}
	if (InCredits > 0)
	{
		Credits.Amount->SetText(FText::Format(
			LOCTEXT("CreateUnspentCredits", "{0} skill {0}|plural(one=credit,other=credits)"), InCredits));
		Credits.Says->SetText(FText::Format(LOCTEXT("CreateUnspentCreditsSay",
			"You keep {0}|plural(one=it,other=these) and can train skills in the game."), InCredits));
	}
	ShowUnspentPart(*Points.Box, InPoints > 0);
	ShowUnspentPart(*Credits.Box, InCredits > 0);
	ShowUnspentPart(*Panel, InPoints > 0 || InCredits > 0);
}

void UAcCharacterCreateUnspent::HandleSpendPoints()
{
	Spend.ExecuteIfBound(true);
}

void UAcCharacterCreateUnspent::HandleSpendCredits()
{
	Spend.ExecuteIfBound(false);
}

#undef LOCTEXT_NAMESPACE
