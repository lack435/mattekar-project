#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarModernBehaviours.h"
#include "MattekarSettingsSubsystem.h"
#include "Components/HorizontalBox.h"

// Settings > Gameplay > Modern Behaviour (ADR 0060): one check box per registered behaviour.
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
		NSLOCTEXT("MattekarSettings", "GameplaySectionModern", "Modern Behaviour"));
	AddVertical(SettingsRows, MakeBody(WidgetTree, TEXT("GameplayModernNote"),
		NSLOCTEXT("MattekarSettings", "GameplayModernNote",
			"Options to modernize the way the game feels outside Original View. Original View behavior doesn't "
			"change.")));
	AddSearchSectionNote(*SettingsRows->GetChildAt(SettingsRows->GetChildrenCount() - 1));
	for (const FMattekarModernBehaviour& Behaviour : Behaviours)
	{
		const FString RowName = Behaviour.Id.ToString().Replace(TEXT("."), TEXT("_"));
		TObjectPtr<UAcUiCheckBox> CheckBox;
		AddVertical(SettingsRows, MakeToggleRow(FName(*RowName), Behaviour.Label, Behaviour.Description, CheckBox),
			FMargin(0.0f, 8.0f, 0.0f, 0.0f));
		FAcUiPayload Payload;
		Payload.Key = Behaviour.Id;
		CheckBox->SetPayload(Payload);
		CheckBox->OnPayloadCheckChanged().AddUObject(this, &UAcSettingsWidget::HandleModernBehaviourChanged);
		ModernBehaviourCheckBoxes.Add(Behaviour.Id, CheckBox);
	}
}

void UAcSettingsWidget::ClearModernBehaviourRowWidgets()
{
	ModernBehaviourCheckBoxes.Reset();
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
				NSLOCTEXT("MattekarSettings", "ModernBehaviourAccessibleWithDefault", "{0}, current {1}{2}, default {3}. {4}"),
				Behaviour.Label, OnOffText(bTicked), ChangedText(bChanged, Presentation.bChangedMarkersSuppressed),
				OnOffText(Behaviour.bDefaultTicked), Behaviour.Description));
			SetToggleChanged(*CheckBox, bChanged);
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
