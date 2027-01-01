#include "AcSettingsWidget.h"

#include "AcSettingsModel.h"
#include "AcSettingsWidgetHelpers.h"
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Kit/AcUiCheckBox.h"
#include "MattekarSettingsSubsystem.h"
#include "Components/HorizontalBox.h"

// Settings > Interface's Window Docking row: off by default (docking confused players), contextual windows (loot,
// Vendor, Crafting, ...) move freely when dragged; on, they dock to the Inventory (ADR 0046 P3). Machine scope,
// applied with Apply; the window manager reads it at each drag.

using AcSettingsWidgetPrivate::AddVertical;

void UAcSettingsWidget::AddWindowDockingRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("WindowDocking"),
		NSLOCTEXT("MattekarSettings", "WindowDocking", "Window Docking"),
		NSLOCTEXT("MattekarSettings", "WindowDockingDescription",
			"Loot, vendor and crafting windows move with the Inventory and dock again when dragged back to it. Off, a window you drag moves on its own."),
		WindowDockingCheckBox), FMargin(0.0f, 8.0f));
	if (WindowDockingCheckBox)
	{
		WindowDockingCheckBox->OnCheckStateChanged.AddUniqueDynamic(this, &UAcSettingsWidget::HandleWindowDockingChanged);
	}
}

void UAcSettingsWidget::ClearWindowDockingRowWidgets()
{
	WindowDockingCheckBox = nullptr;
}

void UAcSettingsWidget::RefreshWindowDockingRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bWindowDocking != Committed.bWindowDocking;
	if (WindowDockingCheckBox)
	{
		WindowDockingCheckBox->SetIsChecked(Draft.bWindowDocking);
		SetSettingsAccessibleText(WindowDockingCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "WindowDockingAccessible",
				"Window Docking, current {0}{1}, default off. Loot, vendor and crafting windows move with the Inventory and dock again when dragged back to it. Off, a window you drag moves on its own. Apply to commit."),
			OnOffText(Draft.bWindowDocking),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetToggleChanged(WindowDockingCheckBox, bChanged);
}

void UAcSettingsWidget::HandleWindowDockingChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftWindowDocking(bChecked);
	}
}

// #8672: Settings > Interface's Open Inventory When Looting row, beside Window Docking. On by default (the Inventory
// opens beside a corpse's or chest's loot window, as before); off, only the loot window opens. Remastered only:
// Original View already leaves the Inventory as the player has it. Machine scope, applied with Apply; the window
// manager reads it when the loot window opens.

void UAcSettingsWidget::AddOpenInventoryWhenLootingRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("OpenInventoryWhenLooting"),
		NSLOCTEXT("MattekarSettings", "OpenInventoryWhenLooting", "Open Inventory When Looting"),
		NSLOCTEXT("MattekarSettings", "OpenInventoryWhenLootingDescription",
			"Opening a corpse or chest also opens your Inventory. Off, only the loot window opens."),
		OpenInventoryWhenLootingCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "OpenInventoryWhenLootingSearchWords", "keep close closed corpse chest bag pack backpack automatically"));
	if (OpenInventoryWhenLootingCheckBox)
	{
		OpenInventoryWhenLootingCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleOpenInventoryWhenLootingChanged);
	}
}

void UAcSettingsWidget::ClearOpenInventoryWhenLootingRowWidgets()
{
	OpenInventoryWhenLootingCheckBox = nullptr;
}

void UAcSettingsWidget::RefreshOpenInventoryWhenLootingRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bOpenInventoryWhenLooting != Committed.bOpenInventoryWhenLooting;
	if (OpenInventoryWhenLootingCheckBox)
	{
		OpenInventoryWhenLootingCheckBox->SetIsChecked(Draft.bOpenInventoryWhenLooting);
		SetSettingsAccessibleText(OpenInventoryWhenLootingCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "OpenInventoryWhenLootingAccessible",
				"Open Inventory When Looting, current {0}{1}, default on. Opening a corpse or chest also opens your Inventory. Off, only the loot window opens. Apply to commit."),
			OnOffText(Draft.bOpenInventoryWhenLooting),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetToggleChanged(OpenInventoryWhenLootingCheckBox, bChanged);
}

void UAcSettingsWidget::HandleOpenInventoryWhenLootingChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftOpenInventoryWhenLooting(bChecked);
	}
}

// #10610: Settings > Interface's Allow Mods to Act on Protected Items row. Off by default: UI mods cannot drop or
// give items the player marked Protected. Machine scope, applied with Apply; UAcUiInventory reads it at dispatch.

void UAcSettingsWidget::AddAllowModsProtectedItemsRow()
{
	AddVertical(SettingsRows, MakeToggleRow(TEXT("AllowModsProtectedItems"),
		NSLOCTEXT("MattekarSettings", "AllowModsProtectedItems", "Allow Mods to Act on Protected Items"),
		NSLOCTEXT("MattekarSettings", "AllowModsProtectedItemsDescription",
			"Off (default): UI mods cannot drop or give items you marked Protected. Turn on to let mods drop or give protected items."),
		AllowModsProtectedItemsCheckBox), FMargin(0.0f, 8.0f));
	AddSearchWords(NSLOCTEXT("MattekarSettings", "AllowModsProtectedItemsSearchWords",
		"mod mods protected drop give item safety lock inventory"));
	if (AllowModsProtectedItemsCheckBox)
	{
		AllowModsProtectedItemsCheckBox->OnCheckStateChanged.AddUniqueDynamic(this,
			&UAcSettingsWidget::HandleAllowModsProtectedItemsChanged);
	}
}

void UAcSettingsWidget::ClearAllowModsProtectedItemsRowWidgets()
{
	AllowModsProtectedItemsCheckBox = nullptr;
}

void UAcSettingsWidget::RefreshAllowModsProtectedItemsRow(const FMattekarLocalSettingsValues& Draft,
	const FMattekarLocalSettingsValues& Committed)
{
	using AcSettingsWidgetPrivate::OnOffText;
	using AcSettingsWidgetPrivate::SetSettingsAccessibleText;
	const bool bChanged = Draft.bAllowModsProtectedItems != Committed.bAllowModsProtectedItems;
	if (AllowModsProtectedItemsCheckBox)
	{
		AllowModsProtectedItemsCheckBox->SetIsChecked(Draft.bAllowModsProtectedItems);
		SetSettingsAccessibleText(AllowModsProtectedItemsCheckBox, FText::Format(
			NSLOCTEXT("MattekarSettings", "AllowModsProtectedItemsAccessible",
				"Allow Mods to Act on Protected Items, current {0}{1}, default off. Off: UI mods cannot drop or give items you marked Protected. Turn on to let mods drop or give protected items. Apply to commit."),
			OnOffText(Draft.bAllowModsProtectedItems),
			AcSettingsWidgetPrivate::ChangedText(bChanged, Presentation.bChangedMarkersSuppressed)));
	}
	SetToggleChanged(AllowModsProtectedItemsCheckBox, bChanged);
}

void UAcSettingsWidget::HandleAllowModsProtectedItemsChanged(bool bChecked)
{
	if (!Shell.bRefreshing && SettingsSubsystem)
	{
		SettingsSubsystem->SetDraftAllowModsProtectedItems(bChecked);
	}
}
