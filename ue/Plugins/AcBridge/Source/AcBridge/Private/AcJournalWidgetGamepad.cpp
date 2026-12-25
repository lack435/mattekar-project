// UAcJournalWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h). The page itself is written in as any
// window's fields are.

#include "AcJournalWidget.h"

#include "AcGamepadWindow.h"
#include "AcJournalModel.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

#define LOCTEXT_NAMESPACE "MattekarJournal"

void UAcJournalWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	if (ActiveTab == 0 && ContractRows && Model && !Model->GetContractValues().IsEmpty())
	{
		Out.Panes = {{ContractRows->GetCachedWidget(), ActiveTab}};
		Out.Detail = ContractDetail->GetCachedWidget();
		Out.RowMarked = [this](const UAcUiListRow& Row) { ActivateContract(Row.GetPayload().Id); };
		Out.RowPress = [this](const UAcUiListRow& Row)
		{
			// Its text shows beside the list already.
			FAcGamepadWindow::FItemPress Press;
			Press.bOnlyPress = true;
			if (AbandonButton->GetIsEnabled())
			{
				Press.OptionsLabel = LOCTEXT("GamepadAbandon", "Abandon...");
				Press.Options = [this, Id = Row.GetPayload().Id]()
				{
					ActivateContract(Id);
					HandleAbandonContract();
				};
			}
			return Press;
		};
	}
	else if (ActiveTab == 1)
	{
		Out.Page = PagesOpenedByGamepad;
	}
	else if (ActiveTab == 2 && PageRows && SearchEdit)
	{
		Out.Panes = {{PageRows->GetCachedWidget(), ActiveTab}, {SearchEdit->GetCachedWidget(), ActiveTab}};
		Out.RowMarked = [this](const UAcUiListRow& Row) { ActivatePage(static_cast<int32>(Row.GetPayload().Id)); };
		Out.RowPress = [this](const UAcUiListRow& Row)
		{
			FAcGamepadWindow::FItemPress Press;
			Press.Label = LOCTEXT("GamepadOpenPage", "Open");
			Press.Act = [this]()
			{
				// At its top, not where the last one was left.
				++PagesOpenedByGamepad;
				SetActiveTab(1);
			};
			if (DeleteButton->GetIsEnabled())
			{
				Press.OptionsLabel = LOCTEXT("GamepadDeletePage", "Delete Page");
				Press.Options = [this, Page = static_cast<int32>(Row.GetPayload().Id)]()
				{
					ActivatePage(Page);
					HandleDeletePage();
				};
			}
			return Press;
		};
	}
}

#undef LOCTEXT_NAMESPACE
