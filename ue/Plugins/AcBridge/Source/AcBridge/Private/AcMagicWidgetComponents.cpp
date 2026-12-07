#include "AcMagicWidget.h"

#include "AcMagicDomain.h"
#include "AcNativePlayerState.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ScrollBox.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

static const TArray<FAcUiListColumn>& ComponentColumns()
{
	static const TArray<FAcUiListColumn> Columns = []
	{
		TArray<FAcUiListColumn> Result;
		Result.SetNum(2);
		Result[0].FillWeight = 1.0f;
		Result[1].FixedWidth = 100.0f;
		Result[1].Align = HAlign_Right;
		Result[1].Kind = EAcUiCellKind::Number;
		return Result;
	}();
	return Columns;
}

UWidget* UAcMagicWidget::BuildComponentsPage()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MagicComponentsPage"));
	ComponentHeader = UAcUiListRow::MakeHeader(Tree, TEXT("MagicComponentHeader"), ComponentColumns(), {
		NSLOCTEXT("MattekarMagic", "ComponentName", "Component"),
		NSLOCTEXT("MattekarMagic", "ComponentDesired", "Desired")});
	Page->AddChildToVerticalBox(ComponentHeader);
	ComponentRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("MagicComponentRows"));
	Page->AddChildToVerticalBox(ComponentRows)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));

	UHorizontalBox* EditRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MagicComponentEdit"));
	ComponentLevel = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("MagicComponentLevel"));
	ComponentLevel->SetRole(EAcUiTextFieldRole::Numeric);
	ComponentLevel->SetPlaceholder(NSLOCTEXT("MattekarMagic", "ComponentLevelPlaceholder", "Desired amount"));
	EditRow->AddChildToHorizontalBox(ComponentLevel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ComponentApply = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MagicComponentApply"));
	ComponentApply->SetLabel(NSLOCTEXT("MattekarMagic", "ComponentApply", "Set amount"));
	ComponentApply->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::HandleComponentApply);
	EditRow->AddChildToHorizontalBox(ComponentApply);
	Page->AddChildToVerticalBox(EditRow);
	return Page;
}

void UAcMagicWidget::RefreshComponentsPage()
{
	if (!Domain || !ComponentRows)
	{
		return;
	}
	if (ComponentRowPool.IsEmpty())
	{
		TArray<FAcNativeComponentDefinition> Components;
		Domain->CopyNativeComponents(Components);
		for (const FAcNativeComponentDefinition& Component : Components)
		{
			UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
				FName(*FString::Printf(TEXT("MagicComponentRow%d"), ComponentRowPool.Num())));
			Row->SetColumns(ComponentColumns());
			Row->SetCellText(0, FText::FromString(Component.Name));
			FAcUiPayload Payload;
			Payload.Id = Component.Id;
			Row->SetPayload(Payload);
			Row->OnPayloadClicked().AddUObject(this, &UAcMagicWidget::HandleComponentSelected);
			ComponentRows->AddChild(Row);
			ComponentRowPool.Add(Row);
		}
	}
	for (UAcUiListRow* Row : ComponentRowPool)
	{
		const uint32 Id = static_cast<uint32>(Row->GetPayload().Id);
		Row->SetSelected(Id == SelectedComponent);
		Row->SetCellText(1, FText::AsNumber(Domain->GetNativeComponentLevel(Id)));
	}
	ComponentLevel->SetIsEnabled(SelectedComponent != 0);
	ComponentApply->SetIsEnabled(SelectedComponent != 0);
}

void UAcMagicWidget::HandleComponentSelected(UAcUiListRow& Row, const FAcUiPayload& Payload)
{
	SelectedComponent = static_cast<uint32>(Payload.Id);
	ComponentLevel->SetError(FText::GetEmpty());
	ComponentLevel->SetText(FText::AsNumber(Domain->GetNativeComponentLevel(SelectedComponent)));
	RefreshComponentsPage();
}

void UAcMagicWidget::HandleComponentApply()
{
	FString Text = ComponentLevel->GetText().ToString();
	Text.ReplaceInline(TEXT(","), TEXT(""));
	int64 Level = 0;
	if (!LexTryParseString(Level, *Text) || Level < 0 || Level > 5000)
	{
		ComponentLevel->SetError(NSLOCTEXT("MattekarMagic", "ComponentRange", "Enter an amount from 0 to 5,000."));
		return;
	}
	if (Domain && Domain->SetNativeComponentLevel(SelectedComponent, static_cast<int32>(Level)))
	{
		ComponentLevel->SetError(FText::GetEmpty());
		ComponentLevel->SetText(FText::AsNumber(Level));
		RefreshComponentsPage();
	}
	else
	{
		ComponentLevel->SetError(NSLOCTEXT("MattekarMagic", "ComponentUnavailable", "The amount could not be set."));
	}
}
