#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarModernBehaviours.h"
#include "MattekarSettingsSubsystem.h"

// Settings > Gameplay > Modern Behaviour (ADR 0060): one check box per registered behaviour, ticked by default.
// The switches are local, machine scope, and take effect on Apply. With none registered the group is not shown.

using AcSettingsWidgetPrivate::AddSectionHeading;
using AcSettingsWidgetPrivate::AddVertical;
using AcSettingsWidgetPrivate::MakeBody;

void UAcSettingsWidget::AddModernBehaviourRows()
{
	const TConstArrayView<FMattekarModernBehaviour> Behaviours = MattekarModernBehaviours::Registered();
	if (Behaviours.IsEmpty())
	{
		return;
	}
	AddSectionHeading(WidgetTree, SettingsRows, TEXT("GameplayModernHeading"),
		NSLOCTEXT("MattekarSettings", "GameplaySectionModern", "MODERN BEHAVIOUR"));
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("GameplayModernNote"),
		NSLOCTEXT("MattekarSettings", "GameplayModernNote",
			"Options to modernize the way the game feels outside Original View. Original View behavior doesn't "
			"change.")));
	for (const FMattekarModernBehaviour& Behaviour : Behaviours)
	{
		const FString RowName = Behaviour.Id.ToString().Replace(TEXT("."), TEXT("_"));
		TObjectPtr<UAcUiCheckBox> CheckBox;
		AddVertical(SettingsRows, MakeToggleRow(FName(*RowName), Behaviour.Label, Behaviour.Description, CheckBox),
			FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		TObjectPtr<UTextBlock> Value = MakeBody(WidgetTree, FName(*(RowName + TEXT("_Value"))), FText::GetEmpty());
		AddVertical(SettingsRows, Value);
		FAcUiPayload Payload;
		Payload.Key = Behaviour.Id;
		CheckBox->SetPayload(Payload);
		CheckBox->OnPayloadCheckChanged().AddUObject(this, &UAcSettingsWidget::HandleModernBehaviourChanged);
		ModernBehaviourCheckBoxes.Add(Behaviour.Id, CheckBox);
		ModernBehaviourValues.Add(Behaviour.Id, Value);
	}
}

void UAcSettingsWidget::ClearModernBehaviourRowWidgets()
{
	ModernBehaviourCheckBoxes.Reset();
	ModernBehaviourValues.Reset();
}

void UAcSettingsWidget::RefreshModernBehaviourRows(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::ChangedText;
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	for (const FMattekarModernBehaviour& Behaviour : MattekarModernBehaviours::Registered())
	{
		const bool bTicked = MattekarModernBehaviours::IsTicked(Draft.ModernSettings, Behaviour.Id);
		const bool bChanged = bTicked != MattekarModernBehaviours::IsTicked(Committed.ModernSettings, Behaviour.Id);
		// A page that is not built has no boxes.
		if (const TObjectPtr<UAcUiCheckBox>* CheckBox = ModernBehaviourCheckBoxes.Find(Behaviour.Id))
		{
			(*CheckBox)->SetIsChecked(bTicked);
			SetSettingsAccessibleText(*CheckBox, FText::Format(
				NSLOCTEXT("MattekarSettings", "ModernBehaviourAccessible", "{0}, current {1}{2}, default on. {3}"),
				Behaviour.Label, OnOffText(bTicked), ChangedText(bChanged, Presentation.bChangedMarkersSuppressed),
				Behaviour.Description));
		}
		if (const TObjectPtr<UTextBlock>* Value = ModernBehaviourValues.Find(Behaviour.Id))
		{
			SetRowValue(*Value, OnOffText(bTicked), bChanged);
		}
	}
}

void UAcSettingsWidget::HandleModernBehaviourChanged(UAcUiCheckBox&, bool bChecked, const FAcUiPayload& Payload)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftModernBehaviour(Payload.Key, bChecked);
	}
}
