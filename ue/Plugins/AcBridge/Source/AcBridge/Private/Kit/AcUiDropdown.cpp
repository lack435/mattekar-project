#include "Kit/AcUiDropdown.h"

#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiClassicArt.h"
#include "AcUiPresentation.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiKitStyle.h"

#include "Algo/Compare.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MattekarKit"

/** Every built kit dropdown, so the kit tooltip can ask whether one's list is open (#2467). */
static TArray<TWeakObjectPtr<UAcUiDropdown>> GAcUiBuiltDropdowns;

bool UAcUiDropdown::IsAnyListOpen()
{
	GAcUiBuiltDropdowns.RemoveAllSwap([](const TWeakObjectPtr<UAcUiDropdown>& Dropdown) { return !Dropdown.IsValid(); });
	for (const TWeakObjectPtr<UAcUiDropdown>& Dropdown : GAcUiBuiltDropdowns)
	{
		if (Dropdown->IsOpen())
		{
			return true;
		}
	}
	return false;
}

UAcUiDropdown::UAcUiDropdown(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Kit controls never take the keyboard: in-world it stays with the game (ADR 0046 section 6).
	InitIsFocusable(false);
	InitScrollBarStyle(AcUiKitStyle::MakeScrollBarStyle(false));
}

const FAcUiDropdownOption* UAcUiDropdown::FindByLabel(const FString& Label) const
{
	return DropdownOptions.FindByPredicate([&Label](const FAcUiDropdownOption& Option)
	{
		return Option.Label.ToString() == Label;
	});
}

const FAcUiDropdownOption* UAcUiDropdown::FindByKey(FName Key) const
{
	return DropdownOptions.FindByPredicate([Key](const FAcUiDropdownOption& Option) { return Option.Key == Key; });
}

void UAcUiDropdown::SetOptions(const TArray<FAcUiDropdownOption>& InOptions)
{
	const bool bSame = InOptions.Num() == DropdownOptions.Num() && GetOptionCount() == InOptions.Num() &&
		Algo::Compare(InOptions, DropdownOptions, [](const FAcUiDropdownOption& A, const FAcUiDropdownOption& B)
		{
			return A.Key == B.Key && A.Label.ToString() == B.Label.ToString();
		});
	if (bSame)
	{
		// The same choices: leave the list alone (an open list stays open).
		return;
	}
	DropdownOptions = InOptions;
	TGuardValue<bool> Guard(bSettingSelection, true);
	ClearOptions();
	for (const FAcUiDropdownOption& Option : DropdownOptions)
	{
		AddOption(Option.Label.ToString());
	}
	if (FindByKey(SelectedKey) == nullptr)
	{
		SelectedKey = DropdownOptions.IsEmpty() ? NAME_None : DropdownOptions[0].Key;
	}
	ShowSelected();
}

bool UAcUiDropdown::SetSelectedKey(FName Key)
{
	if (FindByKey(Key) == nullptr)
	{
		return false;
	}
	SelectedKey = Key;
	TGuardValue<bool> Guard(bSettingSelection, true);
	ShowSelected();
	return true;
}

bool UAcUiDropdown::SelectKey(FName Key)
{
	const FAcUiDropdownOption* Option = FindByKey(Key);
	if (Option == nullptr)
	{
		return false;
	}
	const bool bChanged = SelectedKey != Key;
	SelectedKey = Key;
	{
		TGuardValue<bool> Guard(bSettingSelection, true);
		ShowSelected();
	}
	if (bChanged)
	{
		OnKeyChanged.Broadcast(this, Key);
		KeyChanged.Broadcast(*this, Key);
	}
	return true;
}

void UAcUiDropdown::ShowSelected()
{
	const FAcUiDropdownOption* Option = FindByKey(SelectedKey);
	const int32 Index = Option != nullptr ? FindOptionIndex(Option->Label.ToString()) : INDEX_NONE;
	if (Index == INDEX_NONE)
	{
		ClearSelection();
		return;
	}
	if (MyComboBox.IsValid())
	{
		// Straight to the built box: ClearOptions leaves the old choice's string behind, and
		// SetSelectedOption skips a string that has not changed, which would leave the box empty
		// after SetOptions. Selecting the new option's item shows it (a Direct change).
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const TSharedPtr<FString> Item = UComboBoxString::Options[Index];
PRAGMA_ENABLE_DEPRECATION_WARNINGS
		if (MyComboBox->GetSelectedItem() == Item && CurrentOptionPtr == Item)
		{
			// Already shown (#2467): a window re-asserting its key on every refresh must not touch
			// the box, because the combo closes an open list on any Direct selection, even of
			// the item it already shows.
			return;
		}
		MyComboBox->SetSelectedItem(Item);
		CurrentOptionPtr = Item;
		UpdateOrGenerateWidget(Item);
	}
	else
	{
		// Not built yet: the box shows the selected option's string when it is.
		SetSelectedOption(Option->Label.ToString());
	}
}

void UAcUiDropdown::SetAccessibleLabel(const FText& InAccessibleLabel)
{
	AccessibleLabel = InAccessibleLabel;
	ApplyAccessibleLabel();
	if (!IsTemplate())
	{
		UAcTooltipWidget::Apply(this, AccessibleLabel);
	}
}

void UAcUiDropdown::ApplyAccessibleLabel()
{
#if WITH_ACCESSIBILITY
	if (MyComboBox.IsValid() && !AccessibleLabel.IsEmpty())
	{
		MyComboBox->SetAccessibleBehavior(EAccessibleBehavior::Custom, AccessibleLabel);
	}
#endif
}

void UAcUiDropdown::HandleSelectionChanged(TSharedPtr<FString> Item, ESelectInfo::Type SelectionType)
{
	Super::HandleSelectionChanged(Item, SelectionType);
	if (bSettingSelection || SelectionType == ESelectInfo::Direct || !Item.IsValid())
	{
		return;
	}
	if (const FAcUiDropdownOption* Option = FindByLabel(*Item); Option != nullptr && Option->Key != SelectedKey)
	{
		SelectedKey = Option->Key;
		OnKeyChanged.Broadcast(this, SelectedKey);
		KeyChanged.Broadcast(*this, SelectedKey);
	}
}

TSharedRef<SWidget> UAcUiDropdown::HandleGenerateWidget(TSharedPtr<FString> Item) const
{
	// The shown choice and each row of the open list: body text in the current face, size and
	// contrast (the engine's own reads a font fixed when the box was built).
	const AcUiKitStyle::FButtonPaint Paint = AcUiKitStyle::ResolveButton(EAcUiButtonRole::Secondary,
		AcUiPresentation::IsHighContrast());
	return SNew(SBox)
		.Padding(FMargin(AcUiKitMetrics::DropdownRowPaddingX, AcUiKitMetrics::DropdownRowPaddingY))
		[
			SNew(STextBlock)
			.Text(FText::FromString(Item.IsValid() ? *Item : FString()))
			.Font(AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud))
			.ColorAndOpacity(FSlateColor(Paint.Label))
		];
}

void UAcUiDropdown::ApplyTheme()
{
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	SetWidgetStyle(AcUiKitStyle::MakeDropdownStyle(GetWidgetStyle(), bHighContrast));
	SetItemStyle(AcUiKitStyle::MakeDropdownRowStyle(GetItemStyle(), bHighContrast));
	// #7687 Classic: the box is a bar button, whose gold border would crowd the choice; give it a button's room.
	static constexpr float ClassicExtraX = 6.0f;
	static constexpr float ClassicExtraY = 3.0f;
	const bool bClassicBar = AcUiClassicArt::FindBarButton(AcUiClassicArt::EControlState::Normal, false) != nullptr;
	SetContentPadding(bClassicBar
		? FMargin(AcUiKitMetrics::DropdownPaddingX + ClassicExtraX, AcUiKitMetrics::DropdownPaddingY + ClassicExtraY)
		: FMargin(AcUiKitMetrics::DropdownPaddingX, AcUiKitMetrics::DropdownPaddingY));
	// The shown choice is a generated widget: make it again in the new face and colour.
	if (GetSelectedIndex() != INDEX_NONE)
	{
		UpdateOrGenerateWidget(MakeShared<FString>(GetSelectedOption()));
	}
}

TSharedRef<SWidget> UAcUiDropdown::RebuildWidget()
{
	if (!DropdownOptions.IsEmpty() && GetOptionCount() != DropdownOptions.Num())
	{
		// A designer's options reach the engine's list before it is built.
		TGuardValue<bool> Guard(bSettingSelection, true);
		ClearOptions();
		for (const FAcUiDropdownOption& Option : DropdownOptions)
		{
			AddOption(Option.Label.ToString());
		}
		ShowSelected();
	}
	TSharedRef<SWidget> Built = Super::RebuildWidget();
	if (!IsTemplate() && !IsDesignTime())
	{
		GAcUiBuiltDropdowns.AddUnique(this);
	}
	ApplyAccessibleLabel();
	if (!IsTemplate() && !IsDesignTime() && !PresentationRefreshHandle.IsValid())
	{
		// Text Scale, High Contrast and a theme reload repaint the dropdown (AcTextStyle).
		PresentationRefreshHandle = AcTextStyle::OnPresentationRefresh().AddWeakLambda(this,
			[this]() { ApplyTheme(); });
	}
	ApplyTheme();
	return Built;
}

void UAcUiDropdown::SynchronizeProperties()
{
	Super::SynchronizeProperties();
	ApplyTheme();
}

#if WITH_EDITOR
const FText UAcUiDropdown::GetPaletteCategory()
{
	return LOCTEXT("MattekarPaletteCategory", "Mattekar");
}
#endif

#undef LOCTEXT_NAMESPACE
