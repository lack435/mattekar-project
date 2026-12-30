#include "AcMapWindow.h"

#include "AcDungeonMap.h"
#include "AcDungeonMapService.h"
#include "AcDungeonMapSurface.h"
#include "AcMapCoordinates.h"
#include "AcMapLabels.h"
#include "AcMapModel.h"
#include "AcMapSurface.h"
#include "AcTextStyle.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiTextField.h"
#include "MattekarMapSubsystem.h"

#define LOCTEXT_NAMESPACE "MattekarMap"

// #4956 (ADR 0026 P7, contextual marker editing): a right click on either tab opens the Map's menu for the spot and what
// is under it, and Add and Edit open a dialog over the map; Remove asks there. There is no marker bar under the map.

// The menu's entries, the dialog's buttons and the Remove question carry these.
static const FName GMenuAddHereKey(TEXT("AddHere"));
static const FName GMenuAddAtPlayerKey(TEXT("AddAtPlayer"));
static const FName GMenuEditKey(TEXT("EditMarker"));
static const FName GMenuRemoveKey(TEXT("RemoveMarker"));
static const FName GMenuCopyNameKey(TEXT("CopyName"));
static const FName GMenuCopyCoordinatesKey(TEXT("CopyCoordinates"));
static const FName GMenuTeleportKey(TEXT("Teleport"));
static const FName GDialogSaveKey(TEXT("Save"));
static const FName GDialogCancelKey(TEXT("Cancel"));
static const FName GPromptRemoveKey(TEXT("Remove"));
/** The dialog's card, layout units across. */
static constexpr float GDialogWidth = 440.0f;

static FAcUiMenuItem MakeMenuItem(const FText& Label, const FName& Key, bool bSeparatorBefore)
{
	FAcUiMenuItem Item;
	Item.Label = Label;
	Item.Payload.Key = Key;
	Item.bSeparatorBefore = bSeparatorBefore;
	return Item;
}

UWidget* UAcMapWindow::BuildMarkerDialog()
{
	UWidgetTree& Tree = *WidgetTree;
	// The scrim covers the map while the dialog is open and takes its clicks, so nothing behind it acts.
	MapMarkerDialog = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("MapMarkerDialog"));
	// The window's own dark backdrop, half see-through: the map recedes behind the card but stays in view.
	AcTextStyle::RegisterBrushColor(MapMarkerDialog, AcTextStyle::EAcPaletteRole::Backdrop, 0.55f);
	MapMarkerDialog->SetHorizontalAlignment(HAlign_Center);
	MapMarkerDialog->SetVerticalAlignment(VAlign_Center);
	MapMarkerDialog->SetVisibility(ESlateVisibility::Collapsed);
	USizeBox* Width = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MapMarkerDialogWidth"));
	Width->SetWidthOverride(GDialogWidth);
	MapMarkerDialog->AddChild(Width);
	UBorder* Card = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("MapMarkerDialogCard"));
	AcTextStyle::RegisterBrushColor(Card, AcTextStyle::EAcPaletteRole::PanelRaised);
	Card->SetPadding(FMargin(16.0f, 12.0f));
	Width->AddChild(Card);
	UVerticalBox* Body = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MapMarkerDialogBody"));
	Card->AddChild(Body);
	MapMarkerDialogTitle = AcTextStyle::MakeText(&Tree, TEXT("MapMarkerDialogTitle"), FText::GetEmpty(),
		AcTextStyle::EAcTextRole::Heading, AcTextStyle::EAcTextSurface::Hud);
	if (UVerticalBoxSlot* TitleSlot = Body->AddChildToVerticalBox(MapMarkerDialogTitle))
	{
		TitleSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));
	}

	// The form sits in a confirmation, which puts the Remove question in its place.
	MapMarkerPrompt = Tree.ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("MapMarkerPrompt"));
	MapMarkerPrompt->SetCancelLabel(LOCTEXT("Keep", "Keep"));
	MapMarkerPrompt->OnPayloadConfirmed().AddUObject(this, &UAcMapWindow::HandleMarkerPromptConfirmed);
	MapMarkerPrompt->OnPayloadDismissed().AddUObject(this, &UAcMapWindow::HandleMarkerPromptDismissed);
	Body->AddChildToVerticalBox(MapMarkerPrompt);
	UVerticalBox* Form = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MapMarkerForm"));
	MapMarkerPrompt->AddChild(Form);

	// Each control under its caption.
	const auto MakeGroup = [&Tree](const TCHAR* Name, const FText& Caption, UWidget* Control)
	{
		UVerticalBox* Group = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(),
			FName(FString(Name) + TEXT("Group")));
		UTextBlock* CaptionText = AcTextStyle::MakeText(&Tree, FName(FString(Name) + TEXT("Caption")), Caption,
			AcTextStyle::EAcTextRole::Caption, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(CaptionText, AcTextStyle::EAcPaletteRole::TextMuted);
		if (UVerticalBoxSlot* CaptionSlot = Group->AddChildToVerticalBox(CaptionText))
		{
			CaptionSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
		}
		Group->AddChildToVerticalBox(Control);
		return Group;
	};
	const auto AddRow = [Form](UWidget* Row)
	{
		if (UVerticalBoxSlot* RowSlot = Form->AddChildToVerticalBox(Row))
		{
			RowSlot->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
		}
	};
	const auto MakeField = [&Tree](const TCHAR* Name, const FText& Placeholder)
	{
		UAcUiTextField* Field = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), FName(Name));
		Field->SetRole(EAcUiTextFieldRole::Entry);
		Field->SetPlaceholder(Placeholder);
		return Field;
	};
	const auto MakeDropdown = [&Tree](const TCHAR* Name, const FText& AccessibleLabel,
		const TArray<FAcUiDropdownOption>& Options)
	{
		UAcUiDropdown* Dropdown = Tree.ConstructWidget<UAcUiDropdown>(UAcUiDropdown::StaticClass(), FName(Name));
		Dropdown->SetAccessibleLabel(AccessibleLabel);
		Dropdown->SetOptions(Options);
		return Dropdown;
	};
	MapMarkerName = MakeField(TEXT("MapMarkerName"), LOCTEXT("NamePlaceholder", "Marker"));
	AddRow(MakeGroup(TEXT("MapMarkerName"), LOCTEXT("NameCaption", "Name"), MapMarkerName));
	MapMarkerNote = MakeField(TEXT("MapMarkerNote"), LOCTEXT("NotePlaceholder", "Note (Optional)"));
	AddRow(MakeGroup(TEXT("MapMarkerNote"), LOCTEXT("NoteCaption", "Note"), MapMarkerNote));
	UHorizontalBox* StyleRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MapMarkerStyleRow"));
	MapMarkerIcon = MakeDropdown(TEXT("MapMarkerIcon"), LOCTEXT("IconAccessible", "Marker Icon"), AcMapLabels::IconOptions());
	MapMarkerColor = MakeDropdown(TEXT("MapMarkerColor"), LOCTEXT("ColorAccessible", "Marker Color"),
		AcMapLabels::ColorOptions());
	if (UHorizontalBoxSlot* IconSlot =
		StyleRow->AddChildToHorizontalBox(MakeGroup(TEXT("MapMarkerIcon"), LOCTEXT("IconCaption", "Icon"), MapMarkerIcon)))
	{
		IconSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}
	StyleRow->AddChildToHorizontalBox(MakeGroup(TEXT("MapMarkerColor"), LOCTEXT("ColorCaption", "Color"), MapMarkerColor));
	AddRow(StyleRow);
	// A new marker starts as the first choices (a gold pin), then as the last one added.
	DraftIconKey = AcMapLabels::IconOptions()[0].Key;
	DraftColorKey = AcMapLabels::ColorOptions()[0].Key;

	UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("MapMarkerDialogActions"));
	const auto AddAction = [this, &Tree, Actions](const TCHAR* Name, const FText& Label, EAcUiButtonRole Role,
		const FName& Key, bool bLast)
	{
		UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(Role);
		Button->SetLabel(Label);
		FAcUiPayload Payload;
		Payload.Key = Key;
		Button->SetPayload(Payload);
		Button->OnPayloadClicked().AddUObject(this, &UAcMapWindow::HandleMarkerDialogButton);
		if (UHorizontalBoxSlot* ButtonSlot = Actions->AddChildToHorizontalBox(Button))
		{
			ButtonSlot->SetPadding(FMargin(0.0f, 0.0f, bLast ? 0.0f : AcUiKitMetrics::ConfirmationButtonGap, 0.0f));
		}
		return Button;
	};
	MapMarkerCancel = AddAction(TEXT("MapMarkerCancel"), LOCTEXT("CancelMarker", "Cancel"), EAcUiButtonRole::Secondary,
		GDialogCancelKey, false);
	MapMarkerSave = AddAction(TEXT("MapMarkerSave"), LOCTEXT("SaveMarker", "Save"), EAcUiButtonRole::Primary,
		GDialogSaveKey, true);
	if (UVerticalBoxSlot* ActionsSlot = Form->AddChildToVerticalBox(Actions))
	{
		ActionsSlot->SetHorizontalAlignment(HAlign_Right);
		ActionsSlot->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
	}
	return MapMarkerDialog;
}

void UAcMapWindow::HandleContextMenuRequested(double EastWest, double NorthSouth, const FMattekarMapPoiFeature& Under,
	const FVector2D& ScreenPosition)
{
	if (!Owner || !HasRequiredMapBindings() || IsMarkerDialogOpen())
	{
		return;
	}
	MenuContext = FAcMapMenuContext();
	MenuContext.bHasSpot = AcMapCoordinates::IsWithinContentExtent(EastWest, NorthSouth);
	MenuContext.EastWest = EastWest;
	MenuContext.NorthSouth = NorthSouth;
	FAcMapMarkerRecord Marker;
	if (!Under.Id.IsEmpty() && Under.Count == 1)
	{
		if (Under.Origin == EAcMapPoiOrigin::Personal && Owner->GetPersonalMarker(Under.Id, Marker))
		{
			MenuContext.MarkerId = Under.Id;
		}
		MenuContext.Name = Under.Name;
		// A region's name is painted over an area: its coordinates are the spot's, not its middle's.
		MenuContext.bHasPlace = Under.Category != TEXT("region") &&
			AcMapCoordinates::FromNormalized(Under.Normalized, MenuContext.PlaceEastWest, MenuContext.PlaceNorthSouth);
	}
	OpenMarkerMenu(ScreenPosition);
}

void UAcMapWindow::HandleDungeonContextMenu(const FAcDungeonMapContext& Context)
{
	FAcDungeonMapView View;
	if (!Owner || !HasRequiredMapBindings() || IsMarkerDialogOpen() || !DungeonSurface || !DungeonSurface->GetView(View))
	{
		return;
	}
	MenuContext = FAcMapMenuContext();
	MenuContext.bDungeon = true;
	MenuContext.bHasSpot = Context.bOnFloor;
	MenuContext.Landblock = View.Area->Landblock;
	MenuContext.Cell = Context.Cell;
	MenuContext.Position = Context.Position;
	FAcMapMarkerRecord Marker;
	if (!Context.MarkerId.IsEmpty() && Owner->GetPersonalMarker(Context.MarkerId, Marker))
	{
		MenuContext.MarkerId = Marker.Id;
		MenuContext.Name = Marker.Name;
	}
	OpenMarkerMenu(Context.ScreenPosition);
}

void UAcMapWindow::OpenMarkerMenu(const FVector2D& ScreenPosition)
{
	TArray<FAcUiMenuItem> Items;
	if (!MenuContext.MarkerId.IsEmpty())
	{
		Items.Add(MakeMenuItem(LOCTEXT("MenuEditMarker", "Edit Marker..."), GMenuEditKey, false));
		FAcUiMenuItem Remove = MakeMenuItem(LOCTEXT("MenuRemoveMarker", "Remove Marker..."), GMenuRemoveKey, false);
		Remove.Role = EAcUiButtonRole::Destructive;
		Items.Add(Remove);
	}
	const bool bCopyGroup = !Items.IsEmpty();
	if (!MenuContext.Name.IsEmpty())
	{
		Items.Add(MakeMenuItem(LOCTEXT("MenuCopyName", "Copy Name"), GMenuCopyNameKey, bCopyGroup));
	}
	if (!MenuContext.bDungeon)
	{
		// A dungeon's places have no map coordinates of their own (it is all one landblock's).
		Items.Add(MakeMenuItem(LOCTEXT("MenuCopyCoordinates", "Copy Coordinates"), GMenuCopyCoordinatesKey,
			bCopyGroup && MenuContext.Name.IsEmpty()));
	}
	FAcUiMenuItem AddHere = MakeMenuItem(LOCTEXT("MenuAddHere", "Add Marker Here"), GMenuAddHereKey, !Items.IsEmpty());
	AddHere.bEnabled = MenuContext.bHasSpot;
	AddHere.DisabledReason = MenuContext.bDungeon ? LOCTEXT("AddHereOffFloor", "A marker goes on a floor.")
		: LOCTEXT("AddHereOutside", "That spot is outside the map.");
	Items.Add(AddHere);
	FAcMapMenuContext PlayerSpot;
	FAcUiMenuItem AddAtPlayer = MakeMenuItem(LOCTEXT("MenuAddAtPlayer", "Add Marker Where I Stand"), GMenuAddAtPlayerKey,
		false);
	AddAtPlayer.bEnabled = FindPlayerSpot(PlayerSpot);
	AddAtPlayer.DisabledReason = LOCTEXT("AddAtPlayerUnknown", "Your position isn't known here.");
	Items.Add(AddAtPlayer);
	if (!MenuContext.bDungeon && MenuContext.bHasSpot && Owner && Owner->IsTeleportAllowed())
	{
		// Dev helper (#4917): an admin character's Ctrl+click, offered here too.
		Items.Add(MakeMenuItem(LOCTEXT("MenuTeleport", "Teleport Here"), GMenuTeleportKey, true));
	}
	MapMarkerMenu->SetItems(Items);
	MapMarkerMenu->OpenAt(ScreenPosition);
}

void UAcMapWindow::HandleMarkerMenuChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (!Owner)
	{
		return;
	}
	const FName Key = Payload.Key;
	if (Key == GMenuAddHereKey && MenuContext.bHasSpot)
	{
		OpenAddMarkerDialog(MenuContext);
	}
	else if (Key == GMenuAddAtPlayerKey)
	{
		FAcMapMenuContext Spot;
		if (FindPlayerSpot(Spot))
		{
			OpenAddMarkerDialog(Spot);
		}
	}
	else if (Key == GMenuEditKey)
	{
		OpenEditMarkerDialog(MenuContext.MarkerId);
	}
	else if (Key == GMenuRemoveKey)
	{
		AskRemoveMarker(MenuContext.MarkerId);
	}
	else if (Key == GMenuCopyNameKey)
	{
		CopyToClipboard(MenuContext.Name);
	}
	else if (Key == GMenuCopyCoordinatesKey)
	{
		CopyToClipboard(MenuContext.bHasPlace
			? AcMapCoordinates::Format(MenuContext.PlaceNorthSouth, MenuContext.PlaceEastWest)
			: AcMapCoordinates::Format(MenuContext.NorthSouth, MenuContext.EastWest));
	}
	else if (Key == GMenuTeleportKey)
	{
		FVector2D Normalized;
		if (AcMapCoordinates::ToNormalized(MenuContext.EastWest, MenuContext.NorthSouth, Normalized))
		{
			Owner->RequestTeleport(Normalized);
		}
	}
}

bool UAcMapWindow::FindPlayerSpot(FAcMapMenuContext& OutSpot) const
{
	OutSpot = FAcMapMenuContext();
	if (bShowingDungeon)
	{
		FAcDungeonMapView View;
		if (!DungeonSurface || !DungeonSurface->GetView(View))
		{
			return false;
		}
		const FVector2f At(static_cast<float>(View.Position.X), static_cast<float>(View.Position.Y));
		const int32 FloorIndex = AcDungeonMap::FindFloorAt(*View.Area, At, View.PlayerLevel);
		if (FloorIndex == INDEX_NONE)
		{
			return false;
		}
		OutSpot.bDungeon = true;
		OutSpot.bHasSpot = true;
		OutSpot.Landblock = View.Area->Landblock;
		OutSpot.Cell = View.Area->Floors[FloorIndex].Cell;
		OutSpot.Position = View.Position;
		return true;
	}
	if (!BoundModel || !BoundModel->HasPlayerPosition())
	{
		return false;
	}
	OutSpot.EastWest = BoundModel->GetPlayerCoordinateEastWest();
	OutSpot.NorthSouth = BoundModel->GetPlayerCoordinateNorthSouth();
	OutSpot.bHasSpot = AcMapCoordinates::IsWithinContentExtent(OutSpot.EastWest, OutSpot.NorthSouth);
	return OutSpot.bHasSpot;
}

void UAcMapWindow::OpenAddMarkerDialog(const FAcMapMenuContext& Target)
{
	MarkerTarget = Target;
	MarkerDialog = EAcMapMarkerDialog::Add;
	MarkerDialogId.Reset();
	MapMarkerDialogTitle->SetText(LOCTEXT("AddMarkerTitle", "Add Marker"));
	MapMarkerName->SetText(FText::GetEmpty());
	MapMarkerNote->SetText(FText::GetEmpty());
	MapMarkerIcon->SetSelectedKey(DraftIconKey);
	MapMarkerColor->SetSelectedKey(DraftColorKey);
	MapMarkerSave->SetLabel(LOCTEXT("AddMarkerSave", "Add Marker"));
	MapMarkerDialog->SetVisibility(ESlateVisibility::Visible);
	RequestLayoutSettle();
}

void UAcMapWindow::OpenEditMarkerDialog(const FString& MarkerId)
{
	FAcMapMarkerRecord Marker;
	if (!Owner || !Owner->GetPersonalMarker(MarkerId, Marker))
	{
		return;
	}
	// The marker is the one the details show while it is edited.
	Owner->SelectPersonalMarker(Marker.Id);
	MarkerDialog = EAcMapMarkerDialog::Edit;
	MarkerDialogId = Marker.Id;
	MapMarkerDialogTitle->SetText(LOCTEXT("EditMarkerTitle", "Edit Marker"));
	MapMarkerName->SetText(FText::FromString(Marker.Name));
	MapMarkerNote->SetText(FText::FromString(Marker.Note));
	MapMarkerIcon->SetSelectedKey(FName(Marker.IconKey));
	MapMarkerColor->SetSelectedKey(FName(Marker.ColorKey));
	MapMarkerSave->SetLabel(LOCTEXT("EditMarkerSave", "Save"));
	MapMarkerDialog->SetVisibility(ESlateVisibility::Visible);
	RequestLayoutSettle();
}

void UAcMapWindow::AskRemoveMarker(const FString& MarkerId)
{
	FAcMapMarkerRecord Marker;
	if (!Owner || !Owner->GetPersonalMarker(MarkerId, Marker))
	{
		return;
	}
	MarkerDialog = EAcMapMarkerDialog::Remove;
	MarkerDialogId = Marker.Id;
	MapMarkerDialogTitle->SetText(LOCTEXT("RemoveMarkerTitle", "Remove Marker"));
	MapMarkerDialog->SetVisibility(ESlateVisibility::Visible);
	FAcUiPayload Payload;
	Payload.Key = GPromptRemoveKey;
	Payload.Text = Marker.Id;
	MapMarkerPrompt->Ask(FText::Format(LOCTEXT("RemoveQuestion", "Remove {0}? This can't be undone."),
		FText::FromString(Marker.Name)), LOCTEXT("RemoveConfirm", "Remove"), EAcUiButtonRole::Destructive, Payload,
		EAcUiClaim::Confirmation);
	RequestLayoutSettle();
}

bool UAcMapWindow::IsMarkerDialogOpen() const
{
	return MarkerDialog != EAcMapMarkerDialog::Closed;
}

void UAcMapWindow::CloseMarkerDialog()
{
	if (MarkerDialog == EAcMapMarkerDialog::Closed)
	{
		return;
	}
	MarkerDialog = EAcMapMarkerDialog::Closed;
	MarkerDialogId.Reset();
	// A pending Remove goes unanswered (its dismissal comes back here, already closed).
	if (MapMarkerPrompt && MapMarkerPrompt->IsPending())
	{
		MapMarkerPrompt->Dismiss();
	}
	if (MapMarkerDialog)
	{
		MapMarkerDialog->SetVisibility(ESlateVisibility::Collapsed);
	}
	// A field typed in gives the keyboard back to the game with the dialog.
	if (FSlateApplication::IsInitialized())
	{
		for (UAcUiTextField* Field : {MapMarkerName.Get(), MapMarkerNote.Get()})
		{
			if (Field && Field->HasKeyboardFocus())
			{
				FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
				break;
			}
		}
	}
}

bool UAcMapWindow::DismissForEscape()
{
	if (!IsMarkerDialogOpen())
	{
		return false;
	}
	CloseMarkerDialog();
	return true;
}

void UAcMapWindow::SaveMarkerDialog()
{
	if (!Owner || (MarkerDialog != EAcMapMarkerDialog::Add && MarkerDialog != EAcMapMarkerDialog::Edit))
	{
		return;
	}
	// A marker keeps a name: a blank one is "Marker", as the field's placeholder says.
	FString Name = MapMarkerName->GetText().ToString().TrimStartAndEnd();
	if (Name.IsEmpty())
	{
		Name = LOCTEXT("DefaultMarkerName", "Marker").ToString();
	}
	const FString Note = MapMarkerNote->GetText().ToString();
	const FString IconKey = MapMarkerIcon->GetSelectedKey().ToString();
	const FString ColorKey = MapMarkerColor->GetSelectedKey().ToString();
	bool bStored = false;
	FString Id;
	FString Diagnostic;
	if (MarkerDialog == EAcMapMarkerDialog::Add)
	{
		bStored = MarkerTarget.bDungeon
			? Owner->CreateDungeonMarker(MarkerTarget.Landblock, MarkerTarget.Cell, MarkerTarget.Position, Name, Note,
				IconKey, ColorKey, Id, Diagnostic)
			: Owner->CreatePersonalMarkerAtCoordinates(MarkerTarget.EastWest, MarkerTarget.NorthSouth, Name, Note, IconKey,
				ColorKey, Id, Diagnostic);
		DraftIconKey = FName(IconKey);
		DraftColorKey = FName(ColorKey);
	}
	else
	{
		FAcMapMarkerRecord Stored;
		bStored = Owner->GetPersonalMarker(MarkerDialogId, Stored) &&
			((Name == Stored.Name && Note == Stored.Note && IconKey == Stored.IconKey && ColorKey == Stored.ColorKey) ||
				Owner->UpdatePersonalMarker(Stored.Id, Name, Note, IconKey, ColorKey, Diagnostic));
	}
	// A refusal keeps the dialog, its reason on the Map's status line.
	if (bStored)
	{
		CloseMarkerDialog();
	}
	Refresh();
}

void UAcMapWindow::HandleMarkerDialogButton(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Payload.Key == GDialogSaveKey)
	{
		SaveMarkerDialog();
	}
	else if (Payload.Key == GDialogCancelKey)
	{
		CloseMarkerDialog();
	}
}

void UAcMapWindow::HandleMarkerFieldCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	(void)Text;
	if (CommitMethod == ETextCommit::OnEnter)
	{
		SaveMarkerDialog();
	}
}

void UAcMapWindow::HandleMarkerPromptConfirmed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	FString Diagnostic;
	FAcMapMarkerRecord Kept;
	if (Owner && Payload.Key == GPromptRemoveKey && !Owner->DeletePersonalMarker(Payload.Text, Diagnostic) &&
		Owner->GetPersonalMarker(Payload.Text, Kept))
	{
		// A refused delete keeps the question up, its reason on the Map's status line, as a refused save does.
		AskRemoveMarker(Kept.Id);
	}
	else
	{
		CloseMarkerDialog();
	}
	Refresh();
}

void UAcMapWindow::HandleMarkerPromptDismissed(UAcUiConfirmation& Prompt, const FAcUiPayload& Payload)
{
	(void)Prompt;
	(void)Payload;
	CloseMarkerDialog();
}

#if !UE_BUILD_SHIPPING
bool UAcMapWindow::OpenMarkerMenuForTooling(const FString& MarkerId, double EastWest, double NorthSouth,
	FString& OutResult)
{
	if (!Owner || !HasRequiredMapBindings() || !IsVisible() || bShowingDungeon)
	{
		OutResult = TEXT("refused map_not_showing_dereth");
		return false;
	}
	FMattekarMapPoiFeature Under;
	if (!MarkerId.IsEmpty())
	{
		FAcMapMarkerRecord Marker;
		if (!Owner->GetPersonalMarker(MarkerId, Marker))
		{
			OutResult = TEXT("refused unknown_marker");
			return false;
		}
		Under.Id = Marker.Id;
		Under.Name = Marker.Name;
		Under.Category = TEXT("personal_marker");
		Under.Count = 1;
		Under.Origin = EAcMapPoiOrigin::Personal;
		Under.Normalized = Marker.Normalized;
		EastWest = Marker.EastWest;
		NorthSouth = Marker.NorthSouth;
	}
	const FGeometry& Geometry = MapSurface->GetCachedGeometry();
	HandleContextMenuRequested(EastWest, NorthSouth, Under, Geometry.GetAbsolutePositionAtCoordinates(FVector2D(0.5, 0.5)));
	OutResult = FString::Printf(TEXT("opened items=%d"), MapMarkerMenu->GetItemCount());
	return MapMarkerMenu->GetItemCount() > 0;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMarkerMenuCommand(
	TEXT("ac.Map.MarkerMenu"),
	TEXT("#4956 tooling: open the Map's right-click menu at its middle: 'spot <east-west> <north-south>' for a spot on "
		"Dereth's map, 'selected' for the selected marker, 'close' to close it. Its entries are MapMarkerMenu/Item<n>."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateStatic(
		[](const TArray<FString>& Arguments, UWorld* World, FOutputDevice& Output)
	{
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		UMattekarMapSubsystem* Map = GameInstance ? GameInstance->GetSubsystem<UMattekarMapSubsystem>() : nullptr;
		UAcMapWindow* Window = Map ? Map->GetMapWindow() : nullptr;
		if (!Window)
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_MAP_MARKER_MENU unavailable (no Map window)"));
			return;
		}
		FString Result;
		if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("close"), ESearchCase::IgnoreCase))
		{
			UAcUiContextMenu::CloseOpenMenu();
			Output.Logf(TEXT("AC_MAP_MARKER_MENU closed"));
			return;
		}
		if (Arguments.Num() == 1 && Arguments[0].Equals(TEXT("selected"), ESearchCase::IgnoreCase))
		{
			FAcMapMarkerRecord Selected;
			if (!Map->GetEditedPersonalMarker(Selected))
			{
				Output.Logf(ELogVerbosity::Error, TEXT("AC_MAP_MARKER_MENU refused no_selected_marker"));
				return;
			}
			Window->OpenMarkerMenuForTooling(Selected.Id, 0.0, 0.0, Result);
		}
		else if (Arguments.Num() == 3 && Arguments[0].Equals(TEXT("spot"), ESearchCase::IgnoreCase))
		{
			Window->OpenMarkerMenuForTooling(FString(), FCString::Atod(*Arguments[1]), FCString::Atod(*Arguments[2]), Result);
		}
		else
		{
			Output.Logf(ELogVerbosity::Error, TEXT("AC_MAP_MARKER_MENU: spot <east-west> <north-south>, selected, or close"));
			return;
		}
		Output.Logf(TEXT("AC_MAP_MARKER_MENU %s"), *Result);
	}));
#endif

void UAcMapWindow::CopyToClipboard(const FString& Text)
{
	if (Text.IsEmpty() || !Owner)
	{
		return;
	}
	if (ClipboardForTesting)
	{
		ClipboardForTesting(Text);
	}
	else
	{
		FPlatformApplicationMisc::ClipboardCopy(*Text);
	}
	Owner->SetMarkerPlayerMessage(FText::Format(LOCTEXT("Copied", "Copied {0}."), FText::FromString(Text)).ToString(),
		false);
	Refresh();
}

#undef LOCTEXT_NAMESPACE
