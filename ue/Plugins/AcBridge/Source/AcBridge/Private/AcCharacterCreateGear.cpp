#include "AcCharacterCreateGear.h"

#include "AcCharacterScreenStyle.h"
#include "AcTextStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Image.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/Texture2D.h"

#define LOCTEXT_NAMESPACE "MattekarPreWorld"

/** An item's picture: retail's own size, a little larger. */
static constexpr float GearIconSize = 40.0f;
static constexpr float GearHeadingGap = 10.0f;

static void ShowGearPart(UWidget& Widget, bool bShown)
{
	Widget.SetVisibility(bShown ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Collapsed);
}

void UAcCharacterCreateGear::Build(UWidgetTree& InTree, UVerticalBox& Column)
{
	using namespace AcCharacterScreenStyle;
	Tree = &InTree;
	Panel = MakePanel(InTree, TEXT("PreWorldCreateGearPanel"));
	Column.AddChildToVerticalBox(Panel)->SetPadding(FMargin(0.0f, GroupGap, 0.0f, 0.0f));
	Content = InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateGear"));
	Panel->SetContent(Content);
	UTextBlock* Unused = nullptr;
	Heading = MakeHeading(InTree, TEXT("PreWorldCreateGearHeading"), LOCTEXT("CreateGear", "Starting Gear"), Unused);
	Content->AddChildToVerticalBox(Heading)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GearHeadingGap));
	List = InTree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateGearList"));
	Content->AddChildToVerticalBox(List);
	Words = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateGearWords"), FText(), AcTextStyle::EAcTextRole::Body, BodySize);
	Words->SetAutoWrapText(true);
	Content->AddChildToVerticalBox(Words)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, RowGap));
	Note = AcTextStyle::MakeText(Tree, TEXT("PreWorldCreateGearNote"),
		LOCTEXT("CreateGearNote", "Your server may give other gear."), AcTextStyle::EAcTextRole::Caption, CaptionSize);
	Note->SetAutoWrapText(true);
	AcTextStyle::RegisterTextColor(Note, AcTextStyle::EAcPaletteRole::TextMuted);
	Content->AddChildToVerticalBox(Note);
	ShowGearPart(*Panel, false);
}

void UAcCharacterCreateGear::SetScroll(UScrollBox& Scroll)
{
	InScroll = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("PreWorldCreateGearInScroll"));
	ShowGearPart(*InScroll, false);
	Scroll.AddChild(InScroll);
}

void UAcCharacterCreateGear::AddLine()
{
	const FString Name = FString::Printf(TEXT("PreWorldCreateGearLine%d"), Lines.Num());
	UHorizontalBox* Line = Tree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), FName(Name));
	USizeBox* Frame = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), FName(Name + TEXT("Frame")));
	Frame->SetWidthOverride(GearIconSize);
	Frame->SetHeightOverride(GearIconSize);
	Frame->SetContent(Tree->ConstructWidget<UImage>(UImage::StaticClass(), FName(Name + TEXT("Icon"))));
	Line->AddChildToHorizontalBox(Frame);
	UTextBlock* Label = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Name")), FText(), AcTextStyle::EAcTextRole::Body,
		AcCharacterScreenStyle::BodySize);
	Label->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	UHorizontalBoxSlot* LabelSlot = Line->AddChildToHorizontalBox(Label);
	LabelSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	LabelSlot->SetVerticalAlignment(VAlign_Center);
	LabelSlot->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	List->AddChildToVerticalBox(Line)->SetPadding(FMargin(0.0f, 0.0f, 0.0f, AcCharacterScreenStyle::RowGap));
	Lines.Add(Line);
}

void UAcCharacterCreateGear::Show(const TArray<FAcCharacterCreateGearItem>& Items)
{
	ItemCount = Items.Num();
	while (Lines.Num() < ItemCount)
	{
		AddLine();
	}
	TArray<FText> Names;
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		ShowGearPart(*Lines[Index], Index < ItemCount);
		if (Index >= ItemCount)
		{
			continue;
		}
		const FAcCharacterCreateGearItem& Item = Items[Index];
		UImage* Icon = CastChecked<UImage>(CastChecked<USizeBox>(Lines[Index]->GetChildAt(0))->GetContent());
		if (Icon->GetBrush().GetResourceObject() != Item.Icon)
		{
			Icon->SetBrushFromTexture(Item.Icon);
		}
		Icon->SetVisibility(Item.Icon ? ESlateVisibility::HitTestInvisible : ESlateVisibility::Hidden);
		CastChecked<UTextBlock>(Lines[Index]->GetChildAt(1))->SetText(Item.Name);
		Names.Add(Item.Name);
	}
	const FText All = FText::Join(LOCTEXT("CreateGearBetween", ", "), Names);
	if (!Words->GetText().EqualTo(All))
	{
		Words->SetText(All);
		WordsHeight = 0.0f;
	}
	if (ItemCount == 0)
	{
		ShowGearPart(*Panel, false);
		if (InScroll)
		{
			ShowGearPart(*InScroll, false);
		}
	}
}

void UAcCharacterCreateGear::Fit(float Room)
{
	using namespace AcCharacterScreenStyle;
	if (ItemCount == 0)
	{
		return;
	}
	if (InScroll && InScroll->IsVisible())
	{
		// What is over the panel counts it too.
		Room += static_cast<float>(InScroll->GetDesiredSize().Y);
	}
	if (Words->IsVisible())
	{
		WordsHeight = FMath::Max(WordsHeight, static_cast<float>(Words->GetDesiredSize().Y));
	}
	// Two lines of them, until they have been measured.
	const float WordsNeed = WordsHeight > 0.0f ? WordsHeight : BodySize * 3.0f;
	const float Around = GroupGap + PanelPadding * 2.0f + static_cast<float>(Heading->GetDesiredSize().Y) + GearHeadingGap +
		static_cast<float>(Note->GetDesiredSize().Y);
	const bool bLines = Room >= Around + ItemCount * (GearIconSize + RowGap);
	const bool bWords = !bLines && Room >= Around + WordsNeed + RowGap;
	ShowGearPart(*List, bLines);
	const bool bScrolls = InScroll && !bLines && !bWords;
	if (InScroll && bScrolls != (Content->GetParent() == InScroll))
	{
		if (bScrolls)
		{
			InScroll->AddChildToVerticalBox(Content)->SetPadding(FMargin(0.0f, GroupGap, 0.0f, 0.0f));
		}
		else
		{
			Panel->SetContent(Content);
		}
	}
	ShowGearPart(*Words, bWords || bScrolls);
	ShowGearPart(*Panel, bLines || bWords);
	if (InScroll)
	{
		ShowGearPart(*InScroll, bScrolls);
	}
}

#undef LOCTEXT_NAMESPACE
