#include "AcMagicWidget.h"

#include "AcMagicComponentView.h"
#include "AcMagicDomain.h"
#include "AcNativePlayerState.h"
#include "AcUiInventoryModel.h"
#include "AcUiPresentation.h"
#include "Blueprint/WidgetTree.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/ScrollBox.h"
#include "Components/Spacer.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiHeadedList.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"

// The space under the filter row and over the edit row.
static constexpr float GAcComponentControlGap = 6.0f;
static const FName GAcComponentSortKeys[] = {TEXT("Name"), TEXT("Carried"), TEXT("Desired")};

enum EAcComponentColumn : int32 { ComponentName = 0, ComponentCarried, ComponentDesired, ComponentColumnCount };

static const TArray<FAcUiListColumn>& ComponentColumns()
{
	static const TArray<FAcUiListColumn> Columns = []
	{
		TArray<FAcUiListColumn> Result;
		Result.SetNum(ComponentColumnCount);
		Result[ComponentName].FillWeight = 1.0f;
		for (const int32 Count : {static_cast<int32>(ComponentCarried), static_cast<int32>(ComponentDesired)})
		{
			Result[Count].FixedWidth = 80.0f;
			Result[Count].Align = HAlign_Right;
			Result[Count].Kind = EAcUiCellKind::Number;
		}
		return Result;
	}();
	return Columns;
}

UWidget* UAcMagicWidget::BuildComponentsPage()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Page = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MagicComponentsPage"));

	// #7798: a filter (tooling reaches a segment as MagicComponentFilter/Tab<n>) and, at the row's end, the sort.
	UHorizontalBox* ViewRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MagicComponentView"));
	ComponentFilterStrip = Tree.ConstructWidget<UAcUiTabStrip>(UAcUiTabStrip::StaticClass(), TEXT("MagicComponentFilter"));
	ComponentFilterStrip->SetStyle(EAcUiTabStripStyle::Segmented);
	ComponentFilterStrip->SetLabels({
		NSLOCTEXT("MattekarMagic", "ComponentFilterAll", "All"),
		NSLOCTEXT("MattekarMagic", "ComponentFilterCarried", "In Inventory"),
		NSLOCTEXT("MattekarMagic", "ComponentFilterDesired", "Desired")});
	ComponentFilterStrip->SetSelectedIndex(ComponentFilter);
	ComponentFilterStrip->OnTabSelected.AddUniqueDynamic(this, &UAcMagicWidget::HandleComponentFilterSelected);
	if (UHorizontalBoxSlot* FilterSlot = ViewRow->AddChildToHorizontalBox(ComponentFilterStrip))
	{
		FilterSlot->SetVerticalAlignment(VAlign_Center);
	}
	ViewRow->AddChildToHorizontalBox(Tree.ConstructWidget<USpacer>(USpacer::StaticClass(), TEXT("MagicComponentViewGap")))
		->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ComponentSortDropdown = Tree.ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), TEXT("MagicComponentSort"));
	ComponentSortDropdown->SetAccessibleLabel(NSLOCTEXT("MattekarMagic", "ComponentSortLabel", "Sort Components"));
	ComponentSortDropdown->SetOptions({
		{GAcComponentSortKeys[0], NSLOCTEXT("MattekarMagic", "ComponentSortName", "By Name")},
		{GAcComponentSortKeys[1], NSLOCTEXT("MattekarMagic", "ComponentSortCarried", "Most Carried")},
		{GAcComponentSortKeys[2], NSLOCTEXT("MattekarMagic", "ComponentSortDesired", "Most Desired")}});
	ComponentSortDropdown->SetSelectedKey(GAcComponentSortKeys[ComponentSort]);
	ComponentSortDropdown->OnDropdownKeyChanged().AddUObject(this, &UAcMagicWidget::HandleComponentSortChanged);
	if (UHorizontalBoxSlot* SortSlot = ViewRow->AddChildToHorizontalBox(ComponentSortDropdown))
	{
		SortSlot->SetVerticalAlignment(VAlign_Center);
		SortSlot->SetPadding(FMargin(GAcComponentControlGap, 0.0f, 0.0f, 0.0f));
	}
	if (UVerticalBoxSlot* ViewSlot = Page->AddChildToVerticalBox(ViewRow))
	{
		ViewSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, GAcComponentControlGap));
	}

	ComponentHeader = UAcUiListRow::MakeHeader(Tree, TEXT("MagicComponentHeader"), ComponentColumns(), {
		NSLOCTEXT("MattekarMagic", "ComponentName", "Component"),
		NSLOCTEXT("MattekarMagic", "ComponentCarried", "Carried"),
		NSLOCTEXT("MattekarMagic", "ComponentDesired", "Desired")});
	ComponentRows = Tree.ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("MagicComponentRows"));
	AcUiKitStyle::ApplyScrollBar(*ComponentRows, AcUiPresentation::IsHighContrast());
	UAcUiHeadedList* ListArea = UAcUiHeadedList::Make(Tree, TEXT("MagicComponentListArea"), *ComponentHeader,
		*ComponentRows, 0.0f, true);
	Page->AddChildToVerticalBox(ListArea)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ComponentState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("MagicComponentState"));
	ComponentState->OnPayloadActionClicked().AddUObject(this, &UAcMagicWidget::HandleStateAction);
	ComponentState->SetVisibility(ESlateVisibility::Collapsed);
	ListArea->AddOverlay(*ComponentState);

	UHorizontalBox* EditRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MagicComponentEdit"));
	ComponentLevel = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("MagicComponentLevel"));
	ComponentLevel->SetRole(EAcUiTextFieldRole::Numeric);
	ComponentLevel->SetPlaceholder(NSLOCTEXT("MattekarMagic", "ComponentLevelPlaceholder", "Desired Amount"));
	EditRow->AddChildToHorizontalBox(ComponentLevel)->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	ComponentApply = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MagicComponentApply"));
	ComponentApply->SetLabel(NSLOCTEXT("MattekarMagic", "ComponentApply", "Set Amount"));
	ComponentApply->OnClicked.AddUniqueDynamic(this, &UAcMagicWidget::HandleComponentApply);
	EditRow->AddChildToHorizontalBox(ComponentApply);
	ComponentPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("MagicComponentPrompt"));
	ComponentPrompt->OnPayloadConfirmed().AddUObject(this, &UAcMagicWidget::HandleComponentPromptConfirmed);
	ComponentPrompt->SetContent(EditRow);
	if (UVerticalBoxSlot* EditSlot = Page->AddChildToVerticalBox(ComponentPrompt))
	{
		EditSlot->SetPadding(FMargin(0.0f, GAcComponentControlGap, 0.0f, 0.0f));
	}
	return Page;
}

void UAcMagicWidget::RefreshComponentsPage()
{
	if (!Domain || !ComponentRows)
	{
		return;
	}
	TArray<FAcNativeComponentDefinition> Components;
	Domain->CopyNativeComponents(Components);
	// Until the inventory snapshot is whole, a zero count is unknown, not none carried.
	const bool bCarriedKnown = InventoryModel && InventoryModel->IsValid() && InventoryModel->IsComplete();
	const AcMagicComponentView::EFilter Filter = static_cast<AcMagicComponentView::EFilter>(ComponentFilter);
	const bool bWaitingForInventory = !bCarriedKnown && Filter == AcMagicComponentView::EFilter::Carried;
	TArray<AcMagicComponentView::FEntry> Shown;
	Shown.Reserve(Components.Num());
	for (const FAcNativeComponentDefinition& Component : Components)
	{
		AcMagicComponentView::FEntry& Entry = Shown.AddDefaulted_GetRef();
		Entry.Id = Component.Id;
		Entry.Name = Component.Name;
		Entry.Carried = bCarriedKnown ? InventoryModel->CountHeld(Component.Id) : 0;
		Entry.Desired = Domain->GetNativeComponentLevel(Component.Id);
	}
	if (bWaitingForInventory)
	{
		Shown.Reset();
	}
	AcMagicComponentView::Arrange(Shown, Filter, static_cast<AcMagicComponentView::ESort>(ComponentSort));

	// Rows are pooled by slot and rebound to what the filter and sort show; none leaves or joins the list.
	bool bSelectedShown = false;
	for (int32 Index = 0; Index < Shown.Num(); ++Index)
	{
		if (!ComponentRowPool.IsValidIndex(Index))
		{
			UAcUiListRow* Row = WidgetTree->ConstructWidget<UAcUiListRow>(UAcUiListRow::StaticClass(),
				FName(*FString::Printf(TEXT("MagicComponentRow%d"), Index)));
			Row->SetColumns(ComponentColumns());
			Row->OnPayloadClicked().AddUObject(this, &UAcMagicWidget::HandleComponentSelected);
			ComponentRows->AddChild(Row);
			ComponentRowPool.Add(Row);
		}
		const AcMagicComponentView::FEntry& Entry = Shown[Index];
		UAcUiListRow* Row = ComponentRowPool[Index];
		Row->SetCellText(ComponentName, FText::FromString(Entry.Name));
		Row->SetCellText(ComponentCarried, bCarriedKnown ? FText::AsNumber(Entry.Carried) : FText::GetEmpty());
		Row->SetCellText(ComponentDesired, FText::AsNumber(Entry.Desired));
		FAcUiPayload Payload;
		Payload.Id = Entry.Id;
		Row->SetPayload(Payload);
		Row->SetSelected(Entry.Id == SelectedComponent);
		Row->SetVisibility(ESlateVisibility::Visible);
		bSelectedShown |= Entry.Id == SelectedComponent;
	}
	for (int32 Index = Shown.Num(); Index < ComponentRowPool.Num(); ++Index)
	{
		ComponentRowPool[Index]->SetSelected(false);
		ComponentRowPool[Index]->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (!bSelectedShown && SelectedComponent != 0)
	{
		// A component the filter no longer shows is no longer the one the amount field edits.
		SelectedComponent = 0;
		ComponentLevel->SetError(FText::GetEmpty());
		ComponentLevel->SetText(FText::GetEmpty());
	}

	if (Shown.IsEmpty())
	{
		FAcUiPayload ShowAll;
		ShowAll.Key = AcMagicComponentView::ShowAllActionKey;
		if (Components.IsEmpty())
		{
			ComponentState->SetState(EAcUiStateKind::Loading, NSLOCTEXT("MattekarMagic", "ComponentsLoadingTitle",
				"Waiting for the spell components"), FText::GetEmpty());
			ComponentState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (bWaitingForInventory)
		{
			ComponentState->SetState(EAcUiStateKind::Loading, NSLOCTEXT("MattekarMagic", "ComponentsInventoryLoadingTitle",
				"Waiting for your inventory"), FText::GetEmpty());
			ComponentState->SetAction(FText::GetEmpty(), FAcUiPayload());
		}
		else if (Filter == AcMagicComponentView::EFilter::Carried)
		{
			ComponentState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarMagic", "NoCarriedComponentsTitle",
				"You aren't carrying any spell components"), FText::GetEmpty());
			ComponentState->SetAction(NSLOCTEXT("MattekarMagic", "ShowAllComponents", "Show All Components"), ShowAll);
		}
		else
		{
			ComponentState->SetState(EAcUiStateKind::Empty, NSLOCTEXT("MattekarMagic", "NoDesiredComponentsTitle",
				"No component has a desired amount"), NSLOCTEXT("MattekarMagic", "NoDesiredComponentsDetail",
				"Select a component under All and set the amount you want to keep."));
			ComponentState->SetAction(NSLOCTEXT("MattekarMagic", "ShowAllComponents", "Show All Components"), ShowAll);
		}
	}
	ComponentState->SetVisibility(Shown.IsEmpty() ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	ComponentHeader->SetVisibility(Shown.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	ComponentLevel->SetIsEnabled(SelectedComponent != 0);
	ComponentApply->SetIsEnabled(SelectedComponent != 0);
}

void UAcMagicWidget::FollowSavedComponentView()
{
	if (!Domain)
	{
		return;
	}
	const AcMagicComponentView::EFilter Filter =
		AcMagicComponentView::ParseFilter(Domain->GetSavedComponentOption(AcMagicComponentView::FilterOptionKey));
	const AcMagicComponentView::ESort Sort =
		AcMagicComponentView::ParseSort(Domain->GetSavedComponentOption(AcMagicComponentView::SortOptionKey));
	ComponentFilter = static_cast<int32>(Filter);
	ComponentSort = static_cast<int32>(Sort);
	if (ComponentFilterStrip)
	{
		ComponentFilterStrip->SetSelectedIndex(ComponentFilter);
	}
	if (ComponentSortDropdown)
	{
		ComponentSortDropdown->SetSelectedKey(GAcComponentSortKeys[ComponentSort]);
	}
	if (ComponentRows && ActiveTab == 2)
	{
		RefreshComponentsPage();
		RequestLayoutSettle();
	}
}

void UAcMagicWidget::SetComponentView(int32 Filter, int32 Sort)
{
	const int32 NewFilter = FMath::Clamp(Filter, 0, 2);
	const int32 NewSort = FMath::Clamp(Sort, 0, 2);
	if (NewFilter == ComponentFilter && NewSort == ComponentSort)
	{
		return;
	}
	ComponentFilter = NewFilter;
	ComponentSort = NewSort;
	// A view set other than by a click is marked on its controls too.
	if (ComponentFilterStrip)
	{
		ComponentFilterStrip->SetSelectedIndex(ComponentFilter);
	}
	if (ComponentSortDropdown)
	{
		ComponentSortDropdown->SetSelectedKey(GAcComponentSortKeys[ComponentSort]);
	}
	if (Domain)
	{
		Domain->SaveComponentOption(AcMagicComponentView::FilterOptionKey,
			AcMagicComponentView::FilterValue(static_cast<AcMagicComponentView::EFilter>(ComponentFilter)));
		Domain->SaveComponentOption(AcMagicComponentView::SortOptionKey,
			AcMagicComponentView::SortValue(static_cast<AcMagicComponentView::ESort>(ComponentSort)));
	}
	if (ComponentRows)
	{
		ComponentRows->ScrollToStart();
		RefreshComponentsPage();
		RequestLayoutSettle();
	}
}

void UAcMagicWidget::HandleComponentFilterSelected(int32 Filter)
{
	SetComponentView(Filter, ComponentSort);
}

void UAcMagicWidget::HandleComponentSortChanged(UAcUiDropdown& Dropdown, FName Key)
{
	(void)Dropdown;
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(GAcComponentSortKeys); ++Index)
	{
		if (GAcComponentSortKeys[Index] == Key)
		{
			SetComponentView(ComponentFilter, Index);
			return;
		}
	}
}

void UAcMagicWidget::HandleInventoryChanged()
{
	// Only the Components tab shows what is carried; it re-reads the counts when it is shown again.
	if (bMagicOpen && ActiveTab == 2)
	{
		RefreshComponentsPage();
	}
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
	if (!LexTryParseString(Level, *Text) || Level < 0 || Level > MaxComponentLevel)
	{
		ComponentLevel->SetError(NSLOCTEXT("MattekarMagic", "ComponentRange", "Enter an amount from 0 to 5,000."));
		return;
	}
	SetComponentLevel(SelectedComponent, static_cast<int32>(Level));
}

void UAcMagicWidget::SetComponentLevel(uint32 Id, int32 Level)
{
	if (Domain && Domain->SetNativeComponentLevel(Id, Level))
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
