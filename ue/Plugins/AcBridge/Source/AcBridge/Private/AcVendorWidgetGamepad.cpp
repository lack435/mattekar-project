// UAcVendorWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h).

#include "AcVendorWidget.h"

#include "AcGamepadWindow.h"
#include "AcInventoryDomain.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiStepper.h"

#include "Components/HorizontalBox.h"
#include "Components/ScrollBox.h"

#define LOCTEXT_NAMESPACE "MattekarVendor"

void UAcVendorWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (!StockList || !TradeScroll || !CommitButton || !CategoryDropdown)
	{
		return;
	}
	Out.Panes = {{StockList->GetCachedWidget(), static_cast<int64>(GetTypeHash(ChosenCategory))}, {TradeScroll->GetCachedWidget()}};
	// All, and more than the one category the goods are in.
	if (CategoryDropdown->GetDropdownOptions().Num() > 2)
	{
		Out.ShoulderLabel = LOCTEXT("GamepadCategory", "Category");
		Out.Shoulder = [this](int32 Way) { StepCategory(Way); };
	}
	if (CommitButton->GetIsEnabled())
	{
		Out.MainLabel = CommitButton->GetLabel();
		Out.Main = [this]() { HandleCommitClicked(*CommitButton, FAcUiPayload()); };
		// What is sold is gone, and most sales ask nothing.
		Out.bMainHeld = ArrangedSales > 0;
	}
	Out.RowPress = [this](const UAcUiListRow& Row)
	{
		FAcGamepadWindow::FItemPress Press;
		Press.Label = LOCTEXT("GamepadAdd", "Add");
		Press.OptionsLabel = LOCTEXT("GamepadExamine", "Examine");
		Press.Add = [this, Goods = Row.GetPayload()](int32 Size) { StageRow(Goods, Size); };
		return Press;
	};
	for (int32 Index = 0; Index < ArrangedSales + ArrangedBuys && Index < StagedRows.Num(); ++Index)
	{
		const FAcVendorStagedRow& Staged = StagedRows[Index];
		FAcGamepadWindow::FLine& Line = Out.Lines.AddDefaulted_GetRef();
		Line.Root = Staged.Row->GetCachedWidget();
		Line.Id = Staged.Iid;
		Line.Label = LOCTEXT("GamepadRemove", "Remove");
		Line.Press = [this, Iid = Staged.Iid, bSell = Staged.bSell]()
		{
			SetNote(FText::GetEmpty(), EAcUiTone::Normal);
			Domain->UnstageVendorItem(Iid, bSell);
			ApplyVendor();
		};
		if (!Staged.bSell)
		{
			Line.Step = [Stepper = Staged.Stepper](int32 By) { Stepper->Step(By); };
		}
	}
}

void UAcVendorWidget::StepCategory(int32 Way)
{
	const TArray<FAcUiDropdownOption> Options = CategoryDropdown->GetDropdownOptions();
	const int32 Now = Options.IndexOfByPredicate(
		[this](const FAcUiDropdownOption& Option) { return Option.Key == CategoryDropdown->GetSelectedKey(); });
	CategoryDropdown->SelectKey(Options[(FMath::Max(Now, 0) + Way + Options.Num()) % Options.Num()].Key);
}

#undef LOCTEXT_NAMESPACE
