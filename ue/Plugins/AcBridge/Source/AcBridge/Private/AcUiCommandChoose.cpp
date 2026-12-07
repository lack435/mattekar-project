#include "AcUiCommand.h"

#if !UE_BUILD_SHIPPING

#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcPreWorldScreen.h"
#include "AcLobbyScreen.h"
#include "AcSettingsWidget.h"
#include "AcUiCommandPointer.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"

// #2403: `ac_ui choose <id> <widget> key=<option key>`. A kit dropdown's choice, made as the player's pick from
// its open list makes it (UAcUiDropdown::SelectKey), with no pointer event: the open list is a Slate menu in its
// own OS window, which the pointer ops refuse to touch (menu_open), so the choice goes straight to the control.
// Only a kit dropdown is chosen on (not_dropdown otherwise), so nothing else can be reached this way.

const TCHAR* AcUiCommand::ChooseDropdownOption(UUserWidget& Surface, const FString& WidgetName, FName Key,
	FName& OutPrevious)
{
	OutPrevious = NAME_None;
	if (!Surface.WidgetTree)
	{
		return TEXT("widget_missing");
	}
	const UAcHudPanel* Panel = Cast<UAcHudPanel>(&Surface);
	TArray<UWidget*> Chain;
	UWidget* Widget = AcUiKitChrome::Resolve(*Surface.WidgetTree, Panel ? Panel->GetWindowFrame() : nullptr, WidgetName,
		&Chain);
	if (!Widget)
	{
		return TEXT("widget_missing");
	}
	// A composite's control is shown and enabled only while the composite is.
	Chain.Add(Widget);
	for (const UWidget* Link : Chain)
	{
		for (const UWidget* Each = Link; Each; Each = Each->GetParent())
		{
			if (!Each->IsVisible())
			{
				return TEXT("widget_not_visible");
			}
		}
	}
	UAcUiDropdown* Dropdown = Cast<UAcUiDropdown>(Widget);
	if (!Dropdown)
	{
		return TEXT("not_dropdown");
	}
	for (const UWidget* Link : Chain)
	{
		for (const UWidget* Each = Link; Each; Each = Each->GetParent())
		{
			if (!Each->GetIsEnabled())
			{
				return TEXT("widget_disabled");
			}
		}
	}
	const bool bOffered = Dropdown->GetDropdownOptions().ContainsByPredicate(
		[Key](const FAcUiDropdownOption& Option) { return Option.Key == Key; });
	if (!bOffered)
	{
		return TEXT("option_missing");
	}
	OutPrevious = Dropdown->GetSelectedKey();
	Dropdown->SelectKey(Key);
	return nullptr;
}

bool AcUiCommand::ExecuteChoose(UWorld& World, FName PanelId, const FJsonObject& Params, FUiActionResult& OutResult,
	FString& OutError)
{
	FString WidgetName;
	if (!Params.TryGetStringField(TEXT("widget"), WidgetName) || WidgetName.IsEmpty())
	{
		OutError = TEXT("choose needs widget: the name of a kit dropdown in the panel's own tree");
		return false;
	}
	FString KeyText;
	if (!Params.TryGetStringField(TEXT("key"), KeyText) || KeyText.IsEmpty())
	{
		OutError = TEXT("choose needs key: the option's key (the dropdown's options in the result name them)");
		return false;
	}
	const FName Key(*KeyText);
	const TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("id"), PanelId.ToString());
	Json->SetStringField(TEXT("op"), TEXT("choose"));
	Json->SetStringField(TEXT("widget"), WidgetName);
	Json->SetStringField(TEXT("key"), KeyText);
	OutResult.Json = Json;
	OutResult.StatePanelId = PanelId;
	OutResult.bKeyboardFocus = true;

	UAcHudPanel* Panel = nullptr;
	AcUiPanels::ForEachLivePanel(World, [&Panel, PanelId](UAcHudPanel& Candidate)
	{
		if (!Panel && Candidate.GetHudPanelId() == PanelId)
		{
			Panel = &Candidate;
		}
	});
	UUserWidget* Surface = Panel;
	const TCHAR* Refusal = nullptr;
	if (!Panel)
	{
		// The shells a click reaches: the pre-world screen and the System Menu with its Settings pages.
		Surface = AcUiPanels::FindLiveSurface(World, PanelId);
		const bool bShell = Cast<UAcPreWorldScreen>(Surface) || Cast<UAcSettingsWidget>(Surface) ||
			Cast<UAcLobbyScreen>(Surface);
		Refusal = bShell ? (Surface->IsInViewport() && Surface->IsVisible() ? nullptr : TEXT("panel_not_visible"))
			: Surface ? TEXT("unsupported_panel") : TEXT("panel_missing");
	}
	else if (!Panel->IsInViewport() || !AcHudVisibility::IsEffectivelyVisibleForWorld(Panel->IsVisible(), &World))
	{
		Refusal = TEXT("panel_not_visible");
	}
	FName Previous = NAME_None;
	const AcUiPointer::FOsPointerState OsBefore = AcUiPointer::ReadOsPointerState();
	if (!Refusal)
	{
		Refusal = ChooseDropdownOption(*Surface, WidgetName, Key, Previous);
	}
	if (Refusal)
	{
		Json->SetStringField(TEXT("result"), TEXT("refused"));
		Json->SetStringField(TEXT("reason"), Refusal);
		// What the dropdown offers, when it is one: the keys a retry may name.
		if (FCString::Strcmp(Refusal, TEXT("option_missing")) == 0 && Surface && Surface->WidgetTree)
		{
			const UAcHudPanel* Framed = Cast<UAcHudPanel>(Surface);
			if (const UAcUiDropdown* Dropdown = Cast<UAcUiDropdown>(AcUiKitChrome::Resolve(*Surface->WidgetTree,
				Framed ? Framed->GetWindowFrame() : nullptr, WidgetName)))
			{
				TArray<TSharedPtr<FJsonValue>> Keys;
				for (const FAcUiDropdownOption& Option : Dropdown->GetDropdownOptions())
				{
					Keys.Add(MakeShared<FJsonValueString>(Option.Key.ToString()));
				}
				Json->SetArrayField(TEXT("options"), Keys);
			}
		}
		return true;
	}
	Json->SetStringField(TEXT("previous_key"), Previous.ToString());
	Json->SetStringField(TEXT("result"), Previous == Key ? TEXT("unchanged") : TEXT("chosen"));
	AcUiPointer::ReportOsPointerState(OsBefore, OutResult);
	return true;
}

#endif // !UE_BUILD_SHIPPING
