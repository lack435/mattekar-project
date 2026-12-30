#include "AcMapWindow.h"
#include "AcBridgeLog.h"

#include "AcMapCoordinates.h"
#include "AcMapDerethTime.h"
#include "AcMapInteraction.h"
#include "AcMapLabels.h"
#include "AcMapModel.h"
#include "AcMapRecall.h"
#include "AcInventoryHelpers.h"
#include "AcMapSurface.h"
#include "AcPortalGlyphs.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiCheckBox.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitMetrics.h"
#include "Kit/AcUiStateBlock.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarMapSubsystem.h"

#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/CheckBox.h"
#include "Components/ComboBoxString.h"
#include "Components/EditableTextBox.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/WrapBox.h"
#include "Components/WrapBoxSlot.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Templates/UnrealTemplate.h"

#define LOCTEXT_NAMESPACE "MattekarMap"

// The payload keys the Map's buttons, filters and question carry.
static const FName GAcMapZoomInKey(TEXT("ZoomIn"));
static const FName GAcMapZoomOutKey(TEXT("ZoomOut"));
static const FName GAcMapFollowKey(TEXT("Follow"));
static const FName GAcMapSettingsKey(TEXT("Settings"));
static const FName GAcMapRecallKey(TEXT("Recall"));
static const FName GAcMapReloadKey(TEXT("Reload"));
static const FName GAcMapCanonicalKey(TEXT("canonical"));
static const FName GAcMapUserKey(TEXT("user"));
static const FName GAcMapPersonalKey(TEXT("personal"));
// The smallest the Map resizes to, in layout units.
static const FVector2D GAcMapMinimumSize(640.0, 480.0);
/** Between the position and Dereth's date under the map. */
static constexpr float GAcMapDateGap = 16.0f;
// The share of the viewport's layout units a first open takes.
static constexpr double GAcMapFirstOpenShare = 0.85;

/**
 * A text field that reads its label and what it holds ("Marker name: Home") to a screen reader.
 * The field's own text is its value, so the reader always hears the current one.
 */
static void SetMapFieldAccessibleText(UAcUiTextField* Field, const FText& Label)
{
#if WITH_ACCESSIBILITY
	if (Field != nullptr)
	{
		Field->TakeWidget()->SetAccessibleBehavior(EAccessibleBehavior::Custom, TAttribute<FText>::CreateLambda(
			[Weak = TWeakObjectPtr<UAcUiTextField>(Field), Label]()
			{
				return FText::Format(LOCTEXT("FieldAccessible", "{0}: {1}"), Label,
					Weak.IsValid() ? Weak->GetText() : FText::GetEmpty());
			}));
	}
#else
	(void)Field;
	(void)Label;
#endif
}

UAcMapWindow::UAcMapWindow(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Map");
}

void UAcMapWindow::InitializeMap(UMattekarMapSubsystem* InOwner)
{
	Owner = InOwner;
}

bool UAcMapWindow::HasRequiredMapBindings() const
{
	return MapFrame && WindowChrome && MapSurface && MapState && MapCoordinates && MapDate && MapPoiSearch && MapPoiReload &&
		PoiFilters.Num() == 12 && MapPoiDetails && MapMarkerMenu && MapMarkerDialog && MapMarkerDialogTitle &&
		MapMarkerName && MapMarkerNote && MapMarkerIcon && MapMarkerColor && MapMarkerPrompt && MapMarkerSave &&
		MapMarkerCancel && MapZoomOut && MapZoomIn && MapFollow && MapRecall && MapRecallMenu && MapSettings && MapSettingsMenu && MapClickZoom;
}

void UAcMapWindow::SetMapPresentationVisible(bool bVisible)
{
	bGamepadStarts = bVisible;
	if (!bVisible)
	{
		CancelHudLayoutPointerInteraction();
		if (MapSurface != nullptr)
		{
			MapSurface->ResetPointerGesture();
		}
		// A hidden Map asks nothing: its menus close, and the marker dialog goes as Cancel would (a Remove question
		// unanswered, the marker kept).
		CloseMarkerDialog();
		for (UAcUiContextMenu* Menu : {MapSettingsMenu.Get(), MapMarkerMenu.Get(), MapRecallMenu.Get()})
		{
			if (Menu)
			{
				Menu->Close();
			}
		}
	}
	SetVisibility(bVisible ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed);
	if (MapFrame != nullptr)
	{
		if (bVisible)
		{
			RegisterHudPointerBlocker(MapFrame);
		}
		else
		{
			UnregisterHudPointerBlocker(MapFrame);
		}
	}
}

bool UAcMapWindow::IsMapPointerBlockingRegistered() const
{
	return MapFrame != nullptr && IsHudPointerBlockerRegistered(MapFrame);
}

#if WITH_EDITOR
bool UAcMapWindow::RunPointerAcceptanceProbe(FString& OutResult)
{
	if (MapSurface == nullptr)
	{
		OutResult = TEXT("not_ready: map surface binding is unavailable");
		return false;
	}
	// The probe drives Dereth's surface, which the dungeon tab collapses, and the Map opens on that tab while the
	// player stands in an enclosed area (ADR 0058). Show Dereth: its geometry arrives with the next layout (#6584).
	if (bShowingDungeon)
	{
		ShowDungeonView(false);
		OutResult = TEXT("not_ready: showing the Dereth tab for the surface probe");
		return false;
	}
	return MapSurface->RunPointerAcceptanceProbe(OutResult);
}

bool UAcMapWindow::RunAccessibilityAcceptanceProbe(FString& OutResult)
{
#if WITH_ACCESSIBILITY
	if (!HasRequiredMapBindings() || BoundModel == nullptr || !FSlateApplication::IsInitialized())
	{
		OutResult = TEXT("not_ready: map accessibility controls are unavailable");
		return false;
	}
	const FText PriorName = MapMarkerName->GetText();
	const FText PriorNote = MapMarkerNote->GetText();
	const FName PriorIcon = MapMarkerIcon->GetSelectedKey();
	const FName PriorColor = MapMarkerColor->GetSelectedKey();
	const FText PriorStatus = WindowChrome->GetStatus();
	const EAcUiTone PriorTone = WindowChrome->GetStatusTone();
	const EMattekarMapPlayerPositionState PriorPositionState = BoundModel->GetPlayerPositionState();
	const FVector2D PriorPosition = BoundModel->GetPlayerPositionNormalized();
	const FVector2D PriorCenter = BoundModel->GetCenterNormalized();
	const double PriorEastWest = BoundModel->GetPlayerCoordinateEastWest();
	const double PriorNorthSouth = BoundModel->GetPlayerCoordinateNorthSouth();
	const bool bPriorCoordinateQueryValid = BoundModel->IsPlayerCoordinateQueryValid();
	const uint32 PriorPlayerIdentity = static_cast<uint32>(BoundModel->GetPlayerIdentity());
	const bool bPriorHeadingValid = BoundModel->HasPlayerHeading();
	const float PriorHeading = BoundModel->GetPlayerHeadingDegrees();
	const bool bPriorFollow = BoundModel->IsFollowingPlayer();
	const bool bPriorApproximate = BoundModel->IsPlayerPositionApproximate();
	// An explicit synthetic Available baseline for this editor-only probe; the complete prior state is
	// restored below before returning. Observers may briefly see this test position.
	BoundModel->SetPlayerPosition(true, FVector2D(0.5, 0.5), 0.0, 0.0, true, 0x50000001u);
	BoundModel->SetFollowPlayer(true);
	Refresh();
	// The marker form is the dialog's: open it as "Add marker here" would (nothing is stored; it closes below).
	FAcMapMenuContext Spot;
	Spot.bHasSpot = true;
	OpenAddMarkerDialog(Spot);
	MapMarkerName->SetText(FText::FromString(TEXT("Narrated marker")));
	MapMarkerNote->SetText(FText::FromString(TEXT("Narrated note")));
	MapMarkerIcon->SetSelectedKey(TEXT("waypoint"));
	MapMarkerColor->SetSelectedKey(TEXT("violet"));
	WindowChrome->SetStatus(FText::FromString(TEXT("Narrated status")));

	const TSharedRef<SWidget> NameWidget = MapMarkerName->TakeWidget();
	const TSharedRef<SWidget> NoteWidget = MapMarkerNote->TakeWidget();
	const TSharedRef<SWidget> SearchWidget = MapPoiSearch->TakeWidget();
	const FString NameAccessible = NameWidget->GetAccessibleText().ToString();
	const bool bDynamicValues = NameAccessible.Contains(TEXT("Narrated marker")) &&
		!NameAccessible.Contains(TEXT("UTF-8")) &&
		NoteWidget->GetAccessibleText().ToString().Contains(TEXT("Narrated note")) &&
		MapMarkerIcon->GetAccessibleLabel().ToString() == TEXT("Marker Icon") &&
		MapMarkerColor->GetAccessibleLabel().ToString() == TEXT("Marker Color") &&
		MapMarkerIcon->GetSelectedOption() == TEXT("Waypoint") &&
		MapMarkerColor->GetSelectedOption() == TEXT("Violet") &&
		WindowChrome->GetStatus().ToString() == TEXT("Narrated status");
	const auto IsIconControl = [](const UAcUiButton& Button, const TCHAR* Label)
	{
		return Button.GetRole() == EAcUiButtonRole::Icon && Button.GetAccessibleLabel().ToString() == Label &&
			UAcTooltipWidget::GetText(&Button).ToString() == Label;
	};
	const bool bSemanticControls = IsIconControl(*MapZoomOut, TEXT("Zoom Out")) &&
		IsIconControl(*MapZoomIn, TEXT("Zoom In")) &&
		IsIconControl(*MapFollow, TEXT("Following Your Position")) &&
		IsIconControl(*MapSettings, TEXT("Map Settings")) &&
		WindowChrome->GetCloseButton() != nullptr &&
		WindowChrome->GetCloseButton()->GetAccessibleLabel().ToString() == TEXT("Close Map") &&
		SearchWidget->GetAccessibleText().ToString().StartsWith(TEXT("Search Locations"));
	// ADR 0046 section 6: the window takes no focus, and only its text fields do.
	bool bFocusable = !IsFocusable() && NameWidget->SupportsKeyboardFocus() &&
		NoteWidget->SupportsKeyboardFocus() && SearchWidget->SupportsKeyboardFocus();
	AcUiKitChrome::ForEachNamedWidgetAndKitControl(*WidgetTree, [&bFocusable](UWidget& Widget, const FString&)
	{
		if (Widget.IsA<UButton>() || Widget.IsA<UCheckBox>() || Widget.IsA<UComboBoxString>())
		{
			bFocusable &= !Widget.TakeWidget()->SupportsKeyboardFocus();
		}
	});
	FSlateApplication::Get().SetKeyboardFocus(SearchWidget, EFocusCause::SetDirectly);
	const bool bKeyboardFocus = SearchWidget->HasKeyboardFocus();
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	const bool bFollowAvailable = MapFollow->GetIsEnabled();
	BoundModel->SetPlayerPositionUnavailable(EMattekarMapPlayerPositionState::EnclosedInterior);
	Refresh();
	const bool bFollowEnclosed = !MapFollow->GetIsEnabled() &&
		IsIconControl(*MapFollow, TEXT("Your position isn't shown inside")) &&
		MapCoordinates->GetText().ToString().Contains(TEXT("inside"));
	BoundModel->SetPlayerPositionUnavailable();
	Refresh();
	const bool bFollowGeneric = !MapFollow->GetIsEnabled() &&
		IsIconControl(*MapFollow, TEXT("Your position is unavailable")) &&
		!MapCoordinates->GetText().ToString().Contains(TEXT("inside"));
	if (PriorPositionState == EMattekarMapPlayerPositionState::Available)
	{
		BoundModel->SetPlayerPosition(true, PriorPosition, PriorEastWest, PriorNorthSouth,
			bPriorCoordinateQueryValid, PriorPlayerIdentity, bPriorHeadingValid, PriorHeading);
		if (bPriorApproximate)
		{
			// SetPlayerPosition makes a position authoritative; a retained doorway one stays approximate.
			BoundModel->RetainPlayerPositionApproximate(bPriorHeadingValid, PriorHeading);
		}
	}
	else
	{
		BoundModel->SetPlayerPositionUnavailable(PriorPositionState);
	}
	BoundModel->SetFollowPlayer(bPriorFollow);
	BoundModel->SetCenterNormalized(PriorCenter);
	MapMarkerName->SetText(PriorName);
	MapMarkerNote->SetText(PriorNote);
	MapMarkerIcon->SetSelectedKey(PriorIcon);
	MapMarkerColor->SetSelectedKey(PriorColor);
	CloseMarkerDialog();
	WindowChrome->SetStatus(PriorStatus, PriorTone);
	Refresh();
	OutResult = FString::Printf(
		TEXT("access_values=%d semantics=%d focusable=%d keyboard_focus=%d "
			"follow_available=%d follow_enclosed=%d follow_generic=%d"),
		bDynamicValues ? 1 : 0, bSemanticControls ? 1 : 0,
		bFocusable ? 1 : 0, bKeyboardFocus ? 1 : 0,
		bFollowAvailable ? 1 : 0, bFollowEnclosed ? 1 : 0, bFollowGeneric ? 1 : 0);
	return bDynamicValues && bSemanticControls && bFocusable && bKeyboardFocus &&
		bFollowAvailable && bFollowEnclosed && bFollowGeneric;
#else
	OutResult = TEXT("accessibility support is not compiled");
	return false;
#endif
}
#endif

FVector2D UAcMapWindow::ComputeFirstOpenSize(const FVector2D& ViewportPixels, float ViewportScale)
{
	// The frame's size is in layout units: the viewport's pixels over its DPI scale (UI Scale included).
	const FVector2D Units = ViewportPixels / ViewportScale;
	// 85% of the viewport, at least the resize minimum, but never past the viewport (the frame always fits).
	return FVector2D(
		FMath::Min(FMath::Max(Units.X * GAcMapFirstOpenShare, GAcMapMinimumSize.X), Units.X),
		FMath::Min(FMath::Max(Units.Y * GAcMapFirstOpenShare, GAcMapMinimumSize.Y), Units.Y));
}

void UAcMapWindow::NativeConstruct()
{
	if (MapFrame)
	{
		SetHudLayoutRoot(MapFrame);
		SetHudResizableRoot(MapFrame, GAcMapMinimumSize);
		UWorld* World = GetWorld();
		if (UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr)
		{
			FVector2D Pixels{FVector2D::ZeroVector};
			Client->GetViewportSize(Pixels);
			const float Scale = UWidgetLayoutLibrary::GetViewportScale(Client);
			if (Pixels.X > 1.0 && Pixels.Y > 1.0 && Scale > 0.0f)
			{
				const FVector2D Size = ComputeFirstOpenSize(Pixels, Scale);
				MapFrame->SetWidthOverride(Size.X);
				MapFrame->SetHeightOverride(Size.Y);
			}
		}
	}
	// This viewport-relative size seeds each open, and a saved layout size applies over it
	// (verbatim: a saved size is never reinterpreted). The map captures no reset default
	// (RestoresResizableSizeOnLayoutReset), so ac.HudLayoutReset moves it back but never
	// forces the unclamped authored 1100x760.
	Super::NativeConstruct();
	if (!HasRequiredMapBindings())
	{
		UE_LOG(LogAcUi, Error,
			TEXT("Configured map window authors its own widget tree; the native map window must open instead"));
		return;
	}
	BoundModel = Owner != nullptr ? Owner->GetMapModel() : nullptr;
	MapPoiSearch->OnTextCommitted.AddUniqueDynamic(this, &UAcMapWindow::HandlePoiSearchCommitted);
	for (UAcUiTextField* Field : {MapMarkerName.Get(), MapMarkerNote.Get()})
	{
		Field->OnTextCommitted.AddUniqueDynamic(this, &UAcMapWindow::HandleMarkerFieldCommitted);
	}
	SetMapFieldAccessibleText(MapMarkerName, LOCTEXT("MarkerNameAccessible", "Marker Name"));
	SetMapFieldAccessibleText(MapMarkerNote, LOCTEXT("MarkerNoteAccessible", "Marker Note"));
	SetMapFieldAccessibleText(MapPoiSearch, LOCTEXT("SearchAccessible", "Search Locations"));
	if (Owner != nullptr)
	{
		MapPoiSearch->SetText(FText::FromString(Owner->GetPoiSearchText()));
		for (UAcUiCheckBox* Filter : PoiFilters)
		{
			const FName Key = Filter->GetPayload().Key;
			Filter->SetIsChecked(Key == GAcMapCanonicalKey ? Owner->AreCanonicalPoisVisible()
				: Key == GAcMapUserKey ? Owner->AreUserPoisVisible()
				: Key == GAcMapPersonalKey ? Owner->ArePersonalMarkersVisible()
				: Owner->IsPoiCategoryVisible(Key.ToString()));
		}
	}
	if (BoundModel != nullptr)
	{
		BoundModel->OnChanged.AddUniqueDynamic(this, &UAcMapWindow::Refresh);
	}
	// A theme switch changes the coordinate precision (two decimals under ACUI) without a model change.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { Refresh(); });
	AcShellGamepad::FollowDevice(*this, [this]() { Refresh(); });
	// The surface shows this window's map and asks it for a right click's menu.
	MapSurface->SetMapSubsystem(Owner);
	MapSurface->OnContextMenuRequested().BindUObject(this, &UAcMapWindow::HandleContextMenuRequested);
	BindDungeonView();
	Refresh();
	SetMapPresentationVisible(Owner != nullptr && Owner->IsMapOpen() && Owner->IsPresentationAllowed());
}

void UAcMapWindow::NativeDestruct()
{
	SetMapPresentationVisible(false);
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	if (BoundModel != nullptr)
	{
		BoundModel->OnChanged.RemoveAll(this);
	}
	if (MapSurface != nullptr)
	{
		MapSurface->OnContextMenuRequested().Unbind();
	}
	UnbindDungeonView();
	BoundModel = nullptr;
	Super::NativeDestruct();
}

UWidget* UAcMapWindow::BuildHeaderActions()
{
	UWidgetTree& Tree = *WidgetTree;
	UHorizontalBox* Actions = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
		TEXT("MapHeaderActions"));
	const auto AddAction = [this, &Tree, Actions](const TCHAR* Name, const FName& Key)
	{
		UAcUiButton* Button = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), FName(Name));
		Button->SetRole(EAcUiButtonRole::Icon);
		FAcUiPayload Payload;
		Payload.Key = Key;
		Button->SetPayload(Payload);
		Button->OnPayloadClicked().AddUObject(this, &UAcMapWindow::HandleButtonClicked);
		if (UHorizontalBoxSlot* ButtonSlot = Actions->AddChildToHorizontalBox(Button))
		{
			ButtonSlot->SetVerticalAlignment(VAlign_Center);
		}
		return Button;
	};
	// Recall first and apart from the rest: it moves the character, not the map.
	MapRecall = AddAction(TEXT("MapRecall"), GAcMapRecallKey);
	MapRecall->SetAccessibleLabel(LOCTEXT("Recall", "Recall"));
	UAcTooltipWidget::Apply(MapRecall, LOCTEXT("Recall", "Recall"));
	MapRecall->AddChild(AcPortalGlyphs::MakeRecall(Tree, TEXT("MapRecallGlyph"), 22.0f));
	if (UHorizontalBoxSlot* RecallSlot = Cast<UHorizontalBoxSlot>(MapRecall->Slot))
	{
		RecallSlot->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}
	// Zoom out, zoom in (the stepper's glyphs), then Follow: a crosshair drawn from whole-pixel
	// marks, four ticks in the muted text colour around a dot in the text colour.
	MapZoomOut = AddAction(TEXT("MapZoomOut"), GAcMapZoomOutKey);
	MapZoomOut->SetLabel(FText::FromString(TEXT("-")));
	MapZoomOut->SetAccessibleLabel(LOCTEXT("ZoomOut", "Zoom Out"));
	// #8689: a skin with gems (ACUI) draws the Map page's signs on them instead of the glyphs.
	MapZoomOut->SetSkinSign(TEXT("sym_zoom_out_sm"));
	MapZoomIn = AddAction(TEXT("MapZoomIn"), GAcMapZoomInKey);
	MapZoomIn->SetLabel(FText::FromString(TEXT("+")));
	MapZoomIn->SetAccessibleLabel(LOCTEXT("ZoomIn", "Zoom In"));
	MapZoomIn->SetSkinSign(TEXT("sym_zoom_in_sm"));
	MapFollow = AddAction(TEXT("MapFollow"), GAcMapFollowKey);
	// Refresh keeps it in step with the player's position.
	MapFollow->SetAccessibleLabel(FollowLabel());
	MapFollow->SetSkinSign(TEXT("sym_center_on_character_sm"));
	USizeBox* GlyphBox = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MapFollowGlyph"));
	GlyphBox->SetWidthOverride(16.0f);
	GlyphBox->SetHeightOverride(16.0f);
	GlyphBox->SetVisibility(ESlateVisibility::HitTestInvisible);
	UCanvasPanel* Marks = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MapFollowMarks"));
	GlyphBox->AddChild(Marks);
	const auto AddMark = [&Tree, Marks](const TCHAR* Name, float X, float Y, float Width, float Height,
		AcTextStyle::EAcPaletteRole Role)
	{
		UBorder* Mark = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), FName(Name));
		AcTextStyle::RegisterBrushColor(Mark, Role, 1.0f);
		Mark->SetPadding(FMargin(0.0f));
		if (UCanvasPanelSlot* MarkSlot = Marks->AddChildToCanvas(Mark))
		{
			MarkSlot->SetPosition(FVector2D(X, Y));
			MarkSlot->SetSize(FVector2D(Width, Height));
		}
	};
	using AcTextStyle::EAcPaletteRole;
	AddMark(TEXT("FollowTickTop"), 7.0f, 0.0f, 2.0f, 5.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("FollowTickBottom"), 7.0f, 11.0f, 2.0f, 5.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("FollowTickLeft"), 0.0f, 7.0f, 5.0f, 2.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("FollowTickRight"), 11.0f, 7.0f, 5.0f, 2.0f, EAcPaletteRole::TextMuted);
	AddMark(TEXT("FollowDot"), 6.0f, 6.0f, 4.0f, 4.0f, EAcPaletteRole::Text);
	MapFollow->AddChild(GlyphBox);
	// Then the settings button (the Salvage and Inventory windows' glyph), opening the Map's options menu.
	MapSettings = AddAction(TEXT("MapSettings"), GAcMapSettingsKey);
	MapSettings->SetSkinSign(TEXT("sym_settings_xs"));
	MapSettings->SetAccessibleLabel(LOCTEXT("SettingsLabel", "Map Settings"));
	UAcTooltipWidget::Apply(MapSettings, LOCTEXT("SettingsLabel", "Map Settings"));
	MapSettings->AddChild(AcInventoryHelpers::MakeSettingsGlyph(Tree, TEXT("Map")));
	return Actions;
}

UWidget* UAcMapWindow::BuildSettingsMenuItems()
{
	UWidgetTree& Tree = *WidgetTree;
	UVerticalBox* Items = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MapSettingsItems"));
	MapClickZoom = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("MapClickZoom"));
	MapClickZoom->SetLabel(LOCTEXT("ClickZoomLabel", "Zoom in When I Click a Location"));
	MapClickZoom->SetIsChecked(true);
	UAcTooltipWidget::Apply(MapClickZoom, LOCTEXT("ClickZoomTip",
		"A click on a location or marker centers the map on it and zooms in. Off, the click shows its details and the map stays put."));
	MapClickZoom->OnPayloadCheckChanged().AddUObject(this, &UAcMapWindow::HandleClickZoomChanged);
	if (UVerticalBoxSlot* ItemSlot = Items->AddChildToVerticalBox(MapClickZoom))
	{
		ItemSlot->SetPadding(FMargin(0.0f, 2.0f));
	}
	// ADR 0058: Settings > Interface's Reveal Whole Dungeon Maps, here too, for a player who just wants to see the way.
	MapRevealAll = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), TEXT("MapRevealAll"));
	MapRevealAll->SetLabel(LOCTEXT("RevealAllLabel", "Reveal Whole Dungeon Maps"));
	UAcTooltipWidget::Apply(MapRevealAll, LOCTEXT("RevealAllTip",
		"Show every room of a dungeon, explored or not. What you explore is still kept, so turning this off shows your own map again."));
	MapRevealAll->OnPayloadCheckChanged().AddUObject(this, &UAcMapWindow::HandleRevealAllChanged);
	if (UVerticalBoxSlot* RevealSlot = Items->AddChildToVerticalBox(MapRevealAll))
	{
		RevealSlot->SetPadding(FMargin(0.0f, 2.0f));
	}
	// #2623 (the user's words: "it should be used rarely"): rereading the custom locations file lives here,
	// not on the always-visible search row. It reports on the status line as before.
	MapPoiReload = Tree.ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("MapPoiReload"));
	MapPoiReload->SetRole(EAcUiButtonRole::Ghost);
	MapPoiReload->SetLabel(LOCTEXT("ReloadLocations", "Reload Locations"));
	UAcTooltipWidget::Apply(MapPoiReload, LOCTEXT("ReloadLocationsTip",
		"Read your custom locations file again, after you have edited it."));
	FAcUiPayload ReloadPayload;
	ReloadPayload.Key = GAcMapReloadKey;
	MapPoiReload->SetPayload(ReloadPayload);
	MapPoiReload->OnPayloadClicked().AddUObject(this, &UAcMapWindow::HandleButtonClicked);
	if (UVerticalBoxSlot* ReloadSlot = Items->AddChildToVerticalBox(MapPoiReload))
	{
		ReloadSlot->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 2.0f));
		ReloadSlot->SetHorizontalAlignment(HAlign_Fill);
	}
	return Items;
}

TSharedRef<SWidget> UAcMapWindow::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UWidgetTree& Tree = *WidgetTree;
		UCanvasPanel* Canvas = Tree.ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("MapCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Tree.RootWidget = Canvas;
		// The authored size; each open seeds 85% of the viewport's layout units over it (NativeConstruct).
		MapFrame = Tree.ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("MapFrame"));
		MapFrame->SetWidthOverride(1100.0f);
		MapFrame->SetHeightOverride(760.0f);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(MapFrame))
		{
			FrameSlot->SetAnchors(FAnchors(0.5f, 0.5f));
			FrameSlot->SetAlignment(FVector2D(0.5, 0.5));
			FrameSlot->SetAutoSize(true);
		}
		// The kit's frame: the fixed title, the close (the Map's close through the window manager),
		// the zoom and follow controls in the title row, the status line and the marker actions.
		WindowChrome = Tree.ConstructWidget<UAcUiWindowFrame>(UAcUiWindowFrame::StaticClass(), TEXT("MapWindowFrame"));
		WindowChrome->SetTitle(LOCTEXT("WindowTitle", "Map"));
		MapFrame->AddChild(WindowChrome);
		UVerticalBox* Root = Tree.ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("MapRoot"));
		WindowChrome->AddChild(Root);

		UHorizontalBox* SearchRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(),
			TEXT("MapPoiSearchRow"));
		Root->AddChildToVerticalBox(SearchRow);
		MapPoiSearchRow = SearchRow;
		MapPoiSearch = Tree.ConstructWidget<UAcUiTextField>(UAcUiTextField::StaticClass(), TEXT("MapPoiSearch"));
		MapPoiSearch->SetRole(EAcUiTextFieldRole::Search);
		MapPoiSearch->SetPlaceholder(LOCTEXT("SearchPlaceholder", "Search Locations"));
		if (UHorizontalBoxSlot* SearchSlot = SearchRow->AddChildToHorizontalBox(MapPoiSearch))
		{
			SearchSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			SearchSlot->SetVerticalAlignment(VAlign_Center);
		}

		UWrapBox* FilterRow = Tree.ConstructWidget<UWrapBox>(UWrapBox::StaticClass(), TEXT("MapPoiFilterRow"));
		FilterRow->SetInnerSlotPadding(FVector2D(14.0f, 4.0f));
		if (UVerticalBoxSlot* FilterSlot = Root->AddChildToVerticalBox(FilterRow))
		{
			FilterSlot->SetPadding(FMargin(0.0f, 6.0f));
		}
		MapPoiFilterRow = FilterRow;
		const auto AddFilter = [this, &Tree, FilterRow](const TCHAR* Name, const FText& Label, const TCHAR* Key)
		{
			UAcUiCheckBox* Filter = Tree.ConstructWidget<UAcUiCheckBox>(UAcUiCheckBox::StaticClass(), FName(Name));
			Filter->SetLabel(Label);
			Filter->SetIsChecked(true);
			FAcUiPayload Payload;
			Payload.Key = FName(Key);
			Filter->SetPayload(Payload);
			Filter->OnPayloadCheckChanged().AddUObject(this, &UAcMapWindow::HandleFilterChanged);
			FilterRow->AddChildToWrapBox(Filter);
			PoiFilters.Add(Filter);
		};
		AddFilter(TEXT("MapPoiCities"), LOCTEXT("FilterCities", "Cities"), TEXT("city"));
		AddFilter(TEXT("MapPoiOutposts"), LOCTEXT("FilterOutposts", "Outposts"), TEXT("outpost"));
		AddFilter(TEXT("MapPoiPortals"), LOCTEXT("FilterPortals", "Portals"), TEXT("portal_hub"));
		AddFilter(TEXT("MapPoiLandmarks"), LOCTEXT("FilterLandmarks", "Landmarks"), TEXT("landmark"));
		AddFilter(TEXT("MapPoiDungeons"), LOCTEXT("FilterDungeons", "Dungeons"), TEXT("dungeon"));
		AddFilter(TEXT("MapPoiSettlements"), LOCTEXT("FilterSettlements", "Settlements"), TEXT("settlement"));
		AddFilter(TEXT("MapPoiLifestones"), LOCTEXT("FilterLifestones", "Lifestones"), TEXT("lifestone"));
		AddFilter(TEXT("MapPoiVendors"), LOCTEXT("FilterVendors", "Vendors"), TEXT("vendor"));
		AddFilter(TEXT("MapPoiRegions"), LOCTEXT("FilterRegions", "Regions"), TEXT("region"));
		AddFilter(TEXT("MapPoiCanonical"), LOCTEXT("FilterGame", "Game Locations"), TEXT("canonical"));
		AddFilter(TEXT("MapPoiUser"), LOCTEXT("FilterCustom", "Custom Locations"), TEXT("user"));
		AddFilter(TEXT("MapPersonalMarkers"), LOCTEXT("FilterMine", "My Markers"), TEXT("personal"));

		UOverlay* MapViewport = Tree.ConstructWidget<UOverlay>(UOverlay::StaticClass(), TEXT("MapViewport"));
		if (UVerticalBoxSlot* ViewportSlot = Root->AddChildToVerticalBox(MapViewport))
		{
			ViewportSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		MapSurface = Tree.ConstructWidget<UAcMapSurface>(UAcMapSurface::StaticClass(), TEXT("MapSurface"));
		MapSurface->SetClipping(EWidgetClipping::ClipToBoundsAlways);
		if (UOverlaySlot* SurfaceSlot = MapViewport->AddChildToOverlay(MapSurface))
		{
			SurfaceSlot->SetHorizontalAlignment(HAlign_Fill);
			SurfaceSlot->SetVerticalAlignment(VAlign_Fill);
		}
		MapState = Tree.ConstructWidget<UAcUiStateBlock>(UAcUiStateBlock::StaticClass(), TEXT("MapState"));
		MapState->SetVisibility(ESlateVisibility::Collapsed);
		if (UOverlaySlot* StateSlot = MapViewport->AddChildToOverlay(MapState))
		{
			StateSlot->SetHorizontalAlignment(HAlign_Center);
			StateSlot->SetVerticalAlignment(VAlign_Center);
		}
		MapPoiDetailsOverlay = Tree.ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("MapPoiDetailsPanel"));
		// The hover card is a vellum slip in ink, as the map under it is (#4917 atlas look).
		AcTextStyle::RegisterBrushColor(MapPoiDetailsOverlay, AcTextStyle::EAcPaletteRole::DocumentGround, 0.96f);
		MapPoiDetailsOverlay->SetPadding(FMargin(8.0f, 4.0f));
		MapPoiDetailsOverlay->SetVisibility(ESlateVisibility::Collapsed);
		MapPoiDetails = AcTextStyle::MakeText(&Tree, TEXT("MapPoiDetails"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		AcTextStyle::RegisterTextColor(MapPoiDetails, AcTextStyle::EAcPaletteRole::DocumentInk);
		MapPoiDetails->SetAutoWrapText(true);
		MapPoiDetailsOverlay->AddChild(MapPoiDetails);
		if (UOverlaySlot* DetailsSlot = MapViewport->AddChildToOverlay(MapPoiDetailsOverlay))
		{
			DetailsSlot->SetHorizontalAlignment(HAlign_Left);
			DetailsSlot->SetVerticalAlignment(VAlign_Bottom);
			DetailsSlot->SetPadding(FMargin(8.0f));
		}
		if (UOverlaySlot* DungeonSlot = MapViewport->AddChildToOverlay(BuildDungeonView()))
		{
			DungeonSlot->SetHorizontalAlignment(HAlign_Fill);
			DungeonSlot->SetVerticalAlignment(VAlign_Fill);
		}
		MapCoordinates = AcTextStyle::MakeText(&Tree, TEXT("MapCoordinates"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		MapLineRow = Tree.ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("MapLineRow"));
		if (UVerticalBoxSlot* LineSlot = Root->AddChildToVerticalBox(MapLineRow))
		{
			LineSlot->SetPadding(FMargin(0.0f, 6.0f));
		}
		if (UHorizontalBoxSlot* PositionSlot = MapLineRow->AddChildToHorizontalBox(MapCoordinates))
		{
			PositionSlot->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		}
		MapDate = AcTextStyle::MakeText(&Tree, TEXT("MapDate"), FText::GetEmpty(),
			AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
		MapDate->SetAutoWrapText(false);
		MapDate->SetVisibility(ESlateVisibility::Collapsed);
		if (UHorizontalBoxSlot* DateSlot = MapLineRow->AddChildToHorizontalBox(MapDate))
		{
			DateSlot->SetPadding(FMargin(GAcMapDateGap, 0.0f, 0.0f, 0.0f));
		}
		// #4956: the marker dialog stands over the map (both tabs) while open.
		if (UOverlaySlot* DialogSlot = MapViewport->AddChildToOverlay(BuildMarkerDialog()))
		{
			DialogSlot->SetHorizontalAlignment(HAlign_Fill);
			DialogSlot->SetVerticalAlignment(VAlign_Fill);
		}
		WindowChrome->SetHeaderActions(BuildHeaderActions());
		// The options menu under the settings button and the right click's menu: zero-size anchors in the tree,
		// shown above every window while open (the Salvage and Inventory settings menus' pattern).
		MapSettingsMenu = Tree.ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("MapSettingsMenu"));
		MapSettingsMenu->SetContent(BuildSettingsMenuItems());
		MapRecallMenu = Tree.ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("MapRecallMenu"));
		MapRecallMenu->OnItemChosen().AddUObject(this, &UAcMapWindow::HandleRecallChosen);
		MapMarkerMenu = Tree.ConstructWidget<UAcUiContextMenu>(UAcUiContextMenu::StaticClass(), TEXT("MapMarkerMenu"));
		MapMarkerMenu->OnItemChosen().AddUObject(this, &UAcMapWindow::HandleMarkerMenuChosen);
		for (UAcUiContextMenu* Menu : {MapSettingsMenu.Get(), MapMarkerMenu.Get(), MapRecallMenu.Get()})
		{
			if (UCanvasPanelSlot* MenuSlot = Canvas->AddChildToCanvas(Menu))
			{
				MenuSlot->SetAutoSize(false);
				MenuSlot->SetSize(FVector2D::ZeroVector);
			}
		}
	}
	return Super::RebuildWidget();
}

FText UAcMapWindow::FollowLabel() const
{
	if (bShowingDungeon)
	{
		return DungeonFollowLabel();
	}
	if (BoundModel == nullptr || !BoundModel->HasPlayerPosition())
	{
		return BoundModel != nullptr && BoundModel->IsPlayerInsideEnclosedInterior()
			? LOCTEXT("FollowInside", "Your position isn't shown inside")
			: LOCTEXT("FollowUnavailable", "Your position is unavailable");
	}
	return BoundModel->IsFollowingPlayer() ? LOCTEXT("Following", "Following Your Position")
		: LOCTEXT("Follow", "Follow Your Position");
}

void UAcMapWindow::Refresh()
{
	if (BoundModel == nullptr || !HasRequiredMapBindings())
	{
		return;
	}
	// The map's own state stands over the surface while there is no map to show.
	const EMattekarMapAvailability Availability = BoundModel->GetAvailability();
	const bool bReady = Availability == EMattekarMapAvailability::Ready;
	if (!bReady)
	{
		switch (Availability)
		{
		case EMattekarMapAvailability::Loading:
			MapState->SetState(EAcUiStateKind::Loading, LOCTEXT("Loading", "Loading the map"), FText::GetEmpty());
			break;
		case EMattekarMapAvailability::Invalid:
			MapState->SetState(EAcUiStateKind::Error, LOCTEXT("InvalidTitle", "The map couldn't be loaded"),
				LOCTEXT("InvalidDetail", "Repair Mattekar and try again."));
			break;
		case EMattekarMapAvailability::Unsupported:
			MapState->SetState(EAcUiStateKind::Error,
				LOCTEXT("Unsupported", "This map needs a different version of Mattekar"), FText::GetEmpty());
			break;
		case EMattekarMapAvailability::Unavailable:
		default:
			MapState->SetState(EAcUiStateKind::Unavailable,
				LOCTEXT("UnavailableTitle", "No world map is installed for this server."), FText::GetEmpty());
			break;
		}
	}
	const ESlateVisibility StateVisibility = bReady ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible;
	if (MapState->GetVisibility() != StateVisibility)
	{
		MapState->SetVisibility(StateVisibility);
	}

	// The title row: zoom stops at its limits; Follow is lit while the map follows the player (the
	// kit's toggled plate) and says what a press does, or why it can't.
	const int32 Zoom = BoundModel->GetZoomLevel();
	MapZoomIn->SetIsEnabled(Zoom > AcMapInteraction::MinimumZoomLevel);
	MapZoomOut->SetIsEnabled(Zoom < AcMapInteraction::MaximumZoomLevel);
	MapFollow->SetIsEnabled(BoundModel->HasPlayerPosition());
	MapFollow->SetToggled(BoundModel->HasPlayerPosition() && BoundModel->IsFollowingPlayer());
	const FText Follow = FollowLabel();
	if (!MapFollow->GetAccessibleLabel().EqualTo(Follow))
	{
		MapFollow->SetAccessibleLabel(Follow);
	}

	FText Coordinates;
	if (BoundModel->HasPlayerPosition())
	{
		const FText Position = FText::FromString(AcMapCoordinates::Format(
			BoundModel->GetPlayerCoordinateNorthSouth(), BoundModel->GetPlayerCoordinateEastWest()));
		Coordinates = BoundModel->IsPlayerPositionApproximate()
			? FText::Format(LOCTEXT("PositionApproximate", "Your Position: {0} (approximate)"), Position)
			: (BoundModel->IsPlayerCoordinateQueryValid()
				? FText::Format(LOCTEXT("Position", "Your Position: {0}"), Position)
				: FText::Format(LOCTEXT("PositionEstimated", "Your Position: {0} (estimated)"), Position));
	}
	else
	{
		// The accessibility probe reads "inside" here while the player is enclosed.
		Coordinates = BoundModel->IsPlayerInsideEnclosedInterior()
			? LOCTEXT("PositionInside", "Your position isn't shown inside")
			: LOCTEXT("PositionUnavailable", "Your position is unavailable");
	}
	if (BoundModel->HasCursorCoordinates())
	{
		Coordinates = FText::Format(AcShellGamepad::ForDevice(LOCTEXT("PositionWithCursor", "{0}    Cursor: {1}"),
			LOCTEXT("PositionWithRing", "{0}    Pointing At: {1}")), Coordinates,
			FText::FromString(AcMapCoordinates::Format(
				BoundModel->GetCursorCoordinateNorthSouth(), BoundModel->GetCursorCoordinateEastWest())));
		if (Owner != nullptr && Owner->IsTeleportAllowed() && !AcShellGamepad::IsLeading())
		{
			// Dev helper (#4917): an admin character is told it can teleport there.
			Coordinates = FText::Format(LOCTEXT("PositionWithTeleport", "{0}    (Ctrl+click to teleport)"), Coordinates);
		}
	}
	MapCoordinates->SetText(Coordinates);
	if (Owner == nullptr)
	{
		return;
	}

	const FString Details = Owner->GetPoiDetails();
	if (!MapPoiDetails->GetText().ToString().Equals(Details, ESearchCase::CaseSensitive))
	{
		MapPoiDetails->SetText(FText::FromString(Details));
		// #2495: new details (a hover, a pin) wrap on the paint that shows them; a refresh that keeps them (the
		// cursor's coordinates moving) settles nothing.
		RequestLayoutSettle();
	}
	const ESlateVisibility DetailsVisibility = Details.IsEmpty() ? ESlateVisibility::Collapsed
		: ESlateVisibility::HitTestInvisible;
	if (MapPoiDetailsOverlay->GetVisibility() != DetailsVisibility)
	{
		MapPoiDetailsOverlay->SetVisibility(DetailsVisibility);
	}
	// The marker and reload results are the Map's own: its status line (ADR 0046, footers carry their window's messages).
	const FText Status = FText::FromString(Owner->GetMarkerPlayerMessage());
	const EAcUiTone Tone = Owner->IsMarkerPlayerMessageWarning() ? EAcUiTone::Warning : EAcUiTone::Normal;
	if (!WindowChrome->GetStatus().EqualTo(Status) || WindowChrome->GetStatusTone() != Tone)
	{
		WindowChrome->SetStatus(Status, Tone);
	}

	// A dialog about a marker that went (deleted elsewhere, ac_map) closes, unanswered.
	FAcMapMarkerRecord Marker;
	if ((MarkerDialog == EAcMapMarkerDialog::Edit || MarkerDialog == EAcMapMarkerDialog::Remove) &&
		!Owner->GetPersonalMarker(MarkerDialogId, Marker))
	{
		CloseMarkerDialog();
	}
	RefreshDungeonView();
}

/** Line's width in Block's font, up to a whole unit so that rounding never wraps it. */
static float MeasureLine(const UTextBlock& Block, const FText& Line)
{
	return FMath::CeilToFloat(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Line, Block.GetFont()).X) + 1.0f;
}

bool UAcMapWindow::SyncDerethTime()
{
	FText Text;
	if (Owner && MapLineWidth > 0.0f && FSlateApplication::IsInitialized())
	{
		const float Room = MapLineWidth - MeasureLine(*MapCoordinates, MapCoordinates->GetText()) - GAcMapDateGap;
		for (const FText& Line : AcMapDerethTime::Lines(Owner->GetDerethTime()))
		{
			if (MeasureLine(*MapDate, Line) <= Room)
			{
				Text = Line;
				break;
			}
		}
	}
	if (MapDate->GetText().EqualTo(Text))
	{
		return false;
	}
	MapDate->SetText(Text);
	MapDate->SetVisibility(Text.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
	return true;
}

bool UAcMapWindow::NativeSettleMeasure()
{
	FGeometry Line;
	if (!MapLineRow || !FindSettleGeometry(*MapLineRow, Line))
	{
		return false;
	}
	MapLineWidth = static_cast<float>(Line.GetLocalSize().X);
	return SyncDerethTime();
}

void UAcMapWindow::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (SyncDerethTime())
	{
		// The tick comes after this frame's layout pass: without a settle the new words draw at the old ones' width.
		RequestLayoutSettle();
	}
	SyncDungeonView();
}

void UAcMapWindow::OnHudLayoutPointerCaptureChanged(bool bActive)
{
	if (Owner != nullptr)
	{
		Owner->SetMapPointerGestureActive(bActive);
	}
}

void UAcMapWindow::HandleButtonClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Button;
	if (Owner == nullptr || BoundModel == nullptr)
	{
		return;
	}
	const FName Key = Payload.Key;
	if (Key == GAcMapSettingsKey)
	{
		ToggleSettingsMenu();
		return;
	}
	if (Key == GAcMapRecallKey)
	{
		ToggleRecallMenu();
		return;
	}
	if (bShowingDungeon && (Key == GAcMapZoomInKey || Key == GAcMapZoomOutKey || Key == GAcMapFollowKey))
	{
		HandleDungeonControl(Key == GAcMapZoomInKey ? 1 : Key == GAcMapZoomOutKey ? -1 : 0);
		return;
	}
	if (Key == GAcMapZoomInKey || Key == GAcMapZoomOutKey || Key == GAcMapFollowKey)
	{
		if (Key == GAcMapFollowKey)
		{
			BoundModel->RecenterOnPlayer();
		}
		else
		{
			BoundModel->SetZoomLevel(BoundModel->GetZoomLevel() + (Key == GAcMapZoomInKey ? -1 : 1));
		}
		Owner->SetHoveredPoi(FString());
		BoundModel->SetCursorCoordinates(false);
		return;
	}
	if (Key == GAcMapReloadKey)
	{
		// A menu entry: the choice closes the menu, as a kit menu's entries do.
		if (MapSettingsMenu)
		{
			MapSettingsMenu->Close();
		}
		Owner->ReloadPois();
		return;
	}
	Refresh();
}

void UAcMapWindow::HandleFilterChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	if (Owner == nullptr)
	{
		return;
	}
	if (Payload.Key == GAcMapCanonicalKey)
	{
		Owner->SetCanonicalPoisVisible(bChecked);
	}
	else if (Payload.Key == GAcMapUserKey)
	{
		Owner->SetUserPoisVisible(bChecked);
	}
	else if (Payload.Key == GAcMapPersonalKey)
	{
		Owner->SetPersonalMarkersVisible(bChecked);
	}
	else
	{
		Owner->SetPoiCategoryVisible(Payload.Key.ToString(), bChecked);
	}
}

void UAcMapWindow::ToggleSettingsMenu()
{
	if (!MapSettingsMenu || !MapSettings)
	{
		return;
	}
	if (MapSettingsMenu->IsOpen())
	{
		MapSettingsMenu->Close();
		return;
	}
	MapClickZoom->SetIsChecked(!Owner || Owner->IsClickZoomEnabled());
	if (MapRevealAll)
	{
		MapRevealAll->SetIsChecked(Owner && Owner->IsDungeonRevealAll());
	}
	// Under the button, its right edge on the button's (the title row's right end).
	MapSettingsMenu->OpenBelow(*MapSettings, true);
}

void UAcMapWindow::ToggleRecallMenu()
{
	if (!MapRecallMenu || !MapRecall || !Owner)
	{
		return;
	}
	if (MapRecallMenu->IsOpen())
	{
		MapRecallMenu->Close();
		return;
	}
	TArray<FAcUiMenuItem> Items;
	for (const EAcMapRecall Recall : Owner->GetRecalls())
	{
		FAcUiMenuItem& Item = Items.AddDefaulted_GetRef();
		Item.Label = AcMapRecall::GetLabel(Recall);
		Item.Payload.Aux = static_cast<int32>(Recall);
	}
	if (!Items.IsEmpty())
	{
		MapRecallMenu->SetItems(Items);
		MapRecallMenu->OpenBelow(*MapRecall, true);
	}
}

void UAcMapWindow::HandleRecallChosen(UAcUiContextMenu& Menu, const FAcUiPayload& Payload)
{
	(void)Menu;
	if (Owner)
	{
		Owner->RequestRecall(static_cast<EAcMapRecall>(Payload.Aux));
	}
}

void UAcMapWindow::HandleClickZoomChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Owner)
	{
		Owner->SetClickZoomEnabled(bChecked);
	}
}

void UAcMapWindow::HandleRevealAllChanged(UAcUiCheckBox& CheckBox, bool bChecked, const FAcUiPayload& Payload)
{
	(void)CheckBox;
	(void)Payload;
	if (Owner)
	{
		Owner->SetDungeonRevealAll(bChecked);
	}
}

void UAcMapWindow::HandlePoiSearchCommitted(const FText& Text, ETextCommit::Type CommitMethod)
{
	(void)CommitMethod;
	if (Owner != nullptr)
	{
		Owner->SetPoiSearchText(Text.ToString());
	}
}

#undef LOCTEXT_NAMESPACE
