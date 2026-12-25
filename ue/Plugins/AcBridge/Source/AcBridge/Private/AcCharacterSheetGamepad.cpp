// UAcCharacterSheetWidget for a gamepad that steps through it (#9506, AcGamepadWindow.h).

#include "AcCharacterSheet.h"
#include "AcCharacterSheetInternal.h"
#include "AcGamepadWindow.h"
#include "Components/Overlay.h"
#include "Components/ScrollBox.h"
#include "Kit/AcUiListRow.h"
#include "Kit/AcUiTextField.h"

#define LOCTEXT_NAMESPACE "MattekarCharacter"

void UAcCharacterSheetWidget::DescribeForGamepad(FAcGamepadWindow& Out)
{
	// Skill credits and experience do not come back.
	Out.bAsksOnCancel = true;
	Out.bBusy = Model && Model->IsOperationPending();
	const bool bStats = ActiveTab == EAcCharacterSheetTab::Attributes || ActiveTab == EAcCharacterSheetTab::Skills;
	if (!ContentScroll || !SearchBox || !FooterActions || (!bStats && ActiveTab != EAcCharacterSheetTab::Titles))
	{
		return;
	}
	const int32 Tab = AcCharacterSheetPrivate::TabStripIndex(ActiveTab);
	Out.Panes = {{ContentScroll->GetCachedWidget(), Tab}};
	if (ActiveTab != EAcCharacterSheetTab::Attributes)
	{
		Out.Panes.Add({SearchBox->GetCachedWidget(), Tab});
	}
	if (bStats)
	{
		Out.Actions = FooterActions->GetCachedWidget();
		Out.ActionsLabel = LOCTEXT("GamepadRaiseNow", "Raise");
	}
	Out.RowMarked = [this](const UAcUiListRow& Row)
	{
		const FAcUiPayload Payload = Row.GetPayload();
		SelectRow(static_cast<EAcCharacterSheetRowKind>(Payload.Aux), static_cast<int32>(Payload.Id));
	};
	Out.RowPress = [this](const UAcUiListRow& Row)
	{
		const FAcUiPayload Payload = Row.GetPayload();
		const int32 Id = static_cast<int32>(Payload.Id);
		const EAcCharacterSheetRowKind Kind = static_cast<EAcCharacterSheetRowKind>(Payload.Aux);
		FString Reason;
		FAcGamepadWindow::FItemPress Press;
		if (Kind == EAcCharacterSheetRowKind::Title)
		{
			if (TitleModel && TitleModel->CanSelectTitle(Id, Reason))
			{
				Press.Label = LOCTEXT("SetTitle", "Set as Title");
				Press.Act = [this]() { HandleSetTitleClicked(); };
			}
			else
			{
				// The one the character has.
				Press.bOnlyPress = true;
			}
			return Press;
		}
		FAcCharacterSkillValue Skill;
		const bool bUntrained = Kind == EAcCharacterSheetRowKind::Skill && Model && Model->FindSkill(Id, Skill) &&
			Skill.AdvancementClass == EAcCharacterAdvancementClass::Untrained;
		Press.Label = bUntrained ? LOCTEXT("GamepadTrain", "Train...") : LOCTEXT("GamepadRaise", "Raise...");
		if (bUntrained && Model->CanRequestTrain(Id, Reason))
		{
			Press.Act = [this]() { HandleTrainClicked(); };
		}
		else
		{
			// An action that is off says why.
			Press.bToActions = true;
		}
		return Press;
	};
}

#undef LOCTEXT_NAMESPACE
