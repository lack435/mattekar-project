#include "AcCharacterCreateChoices.h"

#include "AcAudioDomain.h"
#include "AcCharacterScreenStyle.h"
#include "AcTextStyle.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ButtonSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

void UAcCharacterCreateChoiceButton::Bind(int32 InValue, FAcCharacterCreateChosen InChosen)
{
	Value = InValue;
	Chosen = MoveTemp(InChosen);
	OnClicked.AddUniqueDynamic(this, &UAcCharacterCreateChoiceButton::HandleChosen);
}

void UAcCharacterCreateChoiceButton::HandleChosen()
{
	Chosen.ExecuteIfBound(Value);
}

void UAcCharacterCreateChoices::Build(UWidgetTree& InTree, UVerticalBox& InBox, const FString& InStem)
{
	Tree = &InTree;
	Box = &InBox;
	Stem = InStem;
}

void UAcCharacterCreateChoices::AddRow()
{
	const FString Name = FString::Printf(TEXT("%s%d"), *Stem, Rows.Num());
	UAcCharacterCreateChoiceButton* Row = Tree->ConstructWidget<UAcCharacterCreateChoiceButton>(
		UAcCharacterCreateChoiceButton::StaticClass(), FName(Name));
	Row->SetQuiet(true);
	AcTextStyle::BindShellFocus(Row);
	UVerticalBox* Words = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), FName(Name + TEXT("Words")));
	UTextBlock* NameText = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Name")), FText(),
		AcTextStyle::EAcTextRole::Identity, AcCharacterScreenStyle::RowNameSize);
	UTextBlock* DetailText = AcTextStyle::MakeText(Tree, FName(Name + TEXT("Detail")), FText(),
		AcTextStyle::EAcTextRole::Caption, AcCharacterScreenStyle::CaptionSize);
	AcTextStyle::RegisterTextColor(DetailText, AcTextStyle::EAcPaletteRole::TextMuted);
	NameText->SetTextOverflowPolicy(ETextOverflowPolicy::Ellipsis);
	DetailText->SetAutoWrapText(true);
	Words->AddChildToVerticalBox(NameText);
	Words->AddChildToVerticalBox(DetailText)->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
	if (UButtonSlot* Content = Cast<UButtonSlot>(Row->SetContent(Words)))
	{
		Content->SetHorizontalAlignment(HAlign_Fill);
		Content->SetPadding(FMargin(0.0f, -3.0f));
	}
	Row->SetNameTextBlock(NameText);
	Box->AddChildToVerticalBox(Row);
	UAcAudioDomain::BindInterfaceControlInWorld(*Row);
	Rows.Add(Row);
	Names.Add(NameText);
	Details.Add(DetailText);
}

void UAcCharacterCreateChoices::Show(const TArray<FAcCharacterCreateChoice>& Choices, int32 Selected, bool bEnabled)
{
	while (Rows.Num() < Choices.Num())
	{
		AddRow();
	}
	ShownCount = Choices.Num();
	for (int32 Index = 0; Index < Rows.Num(); ++Index)
	{
		const bool bShown = Index < ShownCount;
		Rows[Index]->SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
		if (!bShown)
		{
			continue;
		}
		const FAcCharacterCreateChoice& Choice = Choices[Index];
		Rows[Index]->Bind(Choice.Value, Chosen);
		Rows[Index]->SetIsEnabled(bEnabled);
		Names[Index]->SetText(Choice.Name);
		Details[Index]->SetText(Choice.Detail);
		Details[Index]->SetVisibility(
			Choice.Detail.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
		AcTextStyle::StyleRosterRow(Rows[Index], Choice.Value == Selected, !bEnabled);
	}
}

TArray<UAcCharacterCreateChoiceButton*> UAcCharacterCreateChoices::GetRows() const
{
	TArray<UAcCharacterCreateChoiceButton*> Shown;
	for (int32 Index = 0; Index < ShownCount; ++Index)
	{
		Shown.Add(Rows[Index]);
	}
	return Shown;
}

int32 UAcCharacterCreateChoices::FindPointed(bool bByPointer) const
{
	for (int32 Index = 0; Index < ShownCount; ++Index)
	{
		if (bByPointer ? Rows[Index]->IsHovered() : Rows[Index]->HasKeyboardFocus())
		{
			return Rows[Index]->GetValue();
		}
	}
	return INDEX_NONE;
}
