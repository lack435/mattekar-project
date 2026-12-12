#include "AcHudPanel.h"

#include "AcEditHudDomain.h"
#include "AcInventoryHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiWindowManagerPlacementInternal.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitTypes.h"
#include "Kit/AcUiWindowFrame.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/PanelWidget.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Dom/JsonValue.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"

/**
 * #2316: Edit HUD's name bar over an unframed HUD element (layout units): its least height and width, the padding
 * around its name, the gap between it and the frame, and the gap before the settings button beside it.
 */
static constexpr float GAcEditHudNameBarMinHeight = 22.0f;
static constexpr float GAcEditHudNameBarMinWidth = 48.0f;
static constexpr float GAcEditHudNameBarPaddingX = 8.0f;
static constexpr float GAcEditHudNameBarPaddingY = 3.0f;
static constexpr float GAcEditHudNameBarGap = 2.0f;
static constexpr float GAcEditHudSettingsGap = 3.0f;
/**
 * #2584 (review 29): the resize grip's least size on screen, in pixels, whatever the resolution, UI Scale and Size %:
 * a hit target the pointer finds and a glyph the player sees (1280x720 at UI Scale 0.75 paints a layout unit at half
 * a pixel). The glyph is #2528's three strokes, drawn on an 18-unit design square scaled to the grip.
 */
static constexpr float GAcHudResizeGripMinPixels = 20.0f;
static constexpr float GAcHudResizeGripDesignSize = 18.0f;

void UAcHudPanel::BuildEditHudNameBar(UOverlay& Overlay)
{
	// The drag handle: the element's name on a horn plate (#2316, review 23: "more apparent, larger and/or brighter,
	// the cursor should change to the move cross when over it ... use the bar that appears in this mode like
	// "Action Bar" as the drag handle"). Its size and side are SyncEditHudNameBar's.
	USizeBox* HandleBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HudDragHandle"));
	HandleBox->SetWidthOverride(GAcEditHudNameBarMinWidth);
	HandleBox->SetHeightOverride(GAcEditHudNameBarMinHeight);
	HandleBox->SetCursor(EMouseCursor::CardinalCross);
	UBorder* HandleBorder = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("HudDragHandleBorder"));
	AcTextStyle::RegisterBrushColor(HandleBorder, AcTextStyle::EAcPaletteRole::Accent, 0.95f);
	HandleBorder->SetPadding(FMargin(GAcEditHudNameBarPaddingX, 0.0f));
	HandleBorder->SetHorizontalAlignment(HAlign_Center);
	HandleBorder->SetVerticalAlignment(VAlign_Center);
	HudDragHandleText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("HudDragHandleText"));
	HudDragHandleText->SetText(AcUiPanels::GetDisplayName(GetHudPanelId()));
	HudDragHandleText->SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterText(HudDragHandleText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	AcTextStyle::RegisterTextColor(HudDragHandleText, AcTextStyle::EAcPaletteRole::PanelInset);
	HudDragHandleText->SetVisibility(ESlateVisibility::HitTestInvisible);
	HandleBorder->AddChild(HudDragHandleText);
	HandleBox->AddChild(HandleBorder);
	if (UOverlaySlot* HandleSlot = Overlay.AddChildToOverlay(HandleBox))
	{
		HandleSlot->SetHorizontalAlignment(HAlign_Left);
		HandleSlot->SetVerticalAlignment(VAlign_Top);
		// Just above the content, never over it. Negative slot padding preserves the panel's own size.
		HandleSlot->SetPadding(FMargin(0.0f, -(GAcEditHudNameBarMinHeight + GAcEditHudNameBarGap), 0.0f, 0.0f));
	}
	SetHudDragHandle(HandleBox);
	BuildEditHudSettingsButton(Overlay);
}

void UAcHudPanel::BuildEditHudSettingsButton(UOverlay& Overlay)
{
	// The settings button beside the name bar: the settings glyph the Inventory, Salvage and Map use (review 23: "the
	// settings button should look like our other settings iconography"). SyncEditHudNameBar places it.
	HudElementSettingsBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HudElementSettingsBox"));
	HudElementSettingsBox->SetHeightOverride(GAcEditHudNameBarMinHeight);
	HudElementSettingsBox->SetVisibility(ESlateVisibility::Collapsed);
	HudElementSettingsButton = WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("HudElementSettings"));
	HudElementSettingsButton->SetRole(EAcUiButtonRole::Compact);
	HudElementSettingsButton->AddChild(AcInventoryHelpers::MakeSettingsGlyph(*WidgetTree, TEXT("HudElement")));
	const FText SettingsLabel = FText::Format(NSLOCTEXT("MattekarEditHud", "ElementSettings", "{0} settings"),
		AcUiPanels::GetDisplayName(GetHudPanelId()));
	HudElementSettingsButton->SetAccessibleLabel(SettingsLabel);
	UAcTooltipWidget::Apply(HudElementSettingsButton, SettingsLabel);
	HudElementSettingsButton->OnPayloadClicked().AddUObject(this, &UAcHudPanel::HandleElementSettingsClicked);
	HudElementSettingsBox->AddChild(HudElementSettingsButton);
	if (UOverlaySlot* SettingsSlot = Overlay.AddChildToOverlay(HudElementSettingsBox))
	{
		SettingsSlot->SetHorizontalAlignment(HAlign_Left);
		SettingsSlot->SetVerticalAlignment(VAlign_Top);
		SettingsSlot->SetPadding(FMargin(GAcEditHudNameBarMinWidth + GAcEditHudSettingsGap,
			-(GAcEditHudNameBarMinHeight + GAcEditHudNameBarGap), 0.0f, 0.0f));
	}
}

void UAcHudPanel::BuildHudResizeGrip(UOverlay& Overlay)
{
	// A horn plate as the name bar's, the glyph's strokes in the name's ink; SyncHudResizeGripSize sizes both.
	const bool bTopGrip = GetResizeCorner() == EAcHudResizeCorner::TopRight;
	USizeBox* HandleBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("HudResizeHandle"));
	HandleBox->SetWidthOverride(GAcEditHudNameBarMinHeight);
	HandleBox->SetHeightOverride(GAcEditHudNameBarMinHeight);
	HandleBox->SetCursor(bTopGrip ? EMouseCursor::ResizeSouthWest : EMouseCursor::ResizeSouthEast);
	UAcTooltipWidget::Apply(HandleBox, NSLOCTEXT("MattekarEditHud", "ResizeGrip", "Drag to resize"));
	HudResizeGripPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("HudResizeGripPlate"));
	HudResizeGripPlate->SetPadding(FMargin(0.0f));
	HudResizeGripPlate->SetBrushColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f));
	UCanvasPanel* GripCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("HudResizeGripCanvas"));
	GripCanvas->SetVisibility(ESlateVisibility::HitTestInvisible);
	for (const TCHAR* StrokeName : {TEXT("HudResizeGripSmall"), TEXT("HudResizeGripMedium"), TEXT("HudResizeGripLarge")})
	{
		UBorder* Stroke = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), StrokeName);
		AcTextStyle::RegisterBrushColor(Stroke, AcTextStyle::EAcPaletteRole::PanelInset);
		Stroke->SetVisibility(ESlateVisibility::HitTestInvisible);
		GripCanvas->AddChildToCanvas(Stroke);
	}
	HudResizeGripPlate->AddChild(GripCanvas);
	HandleBox->AddChild(HudResizeGripPlate);
	if (UOverlaySlot* HandleSlot = Overlay.AddChildToOverlay(HandleBox))
	{
		HandleSlot->SetHorizontalAlignment(HAlign_Right);
		HandleSlot->SetVerticalAlignment(bTopGrip ? VAlign_Top : VAlign_Bottom);
	}
	HudResizeHandle = HandleBox;
	HudResizeGripSize = 0.0f;
	SyncHudResizeGripSize(GAcEditHudNameBarMinHeight);
}

/** #2584: the grip glyph's three strokes laid out for a grip Size units square (mirrored top to bottom at the top). */
static void AcLayoutResizeGripGlyph(UWidgetTree& Tree, float Size, bool bTopGrip)
{
	struct FStroke
	{
		const TCHAR* Name = nullptr;
		FVector2D Position{FVector2D::ZeroVector};
		float Width = 0.0f;
	};
	const float Unit = Size / GAcHudResizeGripDesignSize;
	const float Thickness = 1.5f * Unit;
	for (const FStroke& Stroke : {FStroke{TEXT("HudResizeGripSmall"), FVector2D(11.0, 4.0), 4.0f},
		FStroke{TEXT("HudResizeGripMedium"), FVector2D(8.0, 8.0), 7.0f},
		FStroke{TEXT("HudResizeGripLarge"), FVector2D(5.0, 12.0), 10.0f}})
	{
		const UWidget* Widget = Tree.FindWidget(Stroke.Name);
		UCanvasPanelSlot* StrokeSlot = Widget ? Cast<UCanvasPanelSlot>(Widget->Slot) : nullptr;
		if (!StrokeSlot)
		{
			continue;
		}
		const FVector2D Position = Stroke.Position * Unit;
		StrokeSlot->SetPosition(bTopGrip ? FVector2D(Position.X, Size - Thickness - Position.Y) : Position);
		StrokeSlot->SetSize(FVector2D(Stroke.Width * Unit, Thickness));
	}
}

float UAcHudPanel::SyncHudResizeGripSize(float BaseUnits)
{
	USizeBox* HandleBox = Cast<USizeBox>(HudResizeHandle.Get());
	if (!HandleBox)
	{
		return 0.0f;
	}
	// The canvas's layout scale (the DPI curve times UI Scale) and the element's Size %, which scales its frame.
	const float CanvasScale = GetCachedGeometry().GetAccumulatedLayoutTransform().GetScale();
	const double PixelsPerUnit = (CanvasScale > 0.0f ? CanvasScale : 1.0) * FMath::Max(0.01, AppliedElementScale);
	const float Size = FMath::Max(BaseUnits, FMath::CeilToFloat(static_cast<float>(GAcHudResizeGripMinPixels / PixelsPerUnit)));
	if (!FMath::IsNearlyEqual(HudResizeGripSize, Size))
	{
		HudResizeGripSize = Size;
		HandleBox->SetWidthOverride(Size);
		HandleBox->SetHeightOverride(Size);
		AcLayoutResizeGripGlyph(*WidgetTree, Size, GetResizeCorner() == EAcHudResizeCorner::TopRight);
	}
	if (HudResizeGripPlate)
	{
		// Hover (and a resize in progress): the brighter horn, as a kit control lifts under the pointer.
		const bool bHot = bResizingLayout || HandleBox->IsHovered();
		const FLinearColor Wanted = bHot ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::AccentStrong)
			: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f);
		if (!HudResizeGripPlate->GetBrushColor().Equals(Wanted))
		{
			HudResizeGripPlate->SetBrushColor(Wanted);
		}
	}
	return Size;
}

void UAcHudPanel::HandleElementSettingsClicked(UAcUiButton& Button, const FAcUiPayload& Payload)
{
	(void)Payload;
	if (UAcEditHudDomain* EditHud = UAcEditHudDomain::FindEditing(GetWorld()))
	{
		const FGeometry& Geometry = Button.GetCachedGeometry();
		EditHud->OpenElementMenu(*this, FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5)));
	}
}

/** Slot's alignment and padding become these; true when they changed. */
static bool AcSetOverlaySlot(UOverlaySlot& Slot, EHorizontalAlignment Horizontal, EVerticalAlignment Vertical,
	const FMargin& Padding)
{
	if (Slot.GetHorizontalAlignment() == Horizontal && Slot.GetVerticalAlignment() == Vertical && Slot.GetPadding() == Padding)
	{
		return false;
	}
	Slot.SetHorizontalAlignment(Horizontal);
	Slot.SetVerticalAlignment(Vertical);
	Slot.SetPadding(Padding);
	return true;
}

void UAcHudPanel::SyncAuthoredHandleSettings()
{
	// A mod's own handle (its Blueprint HudDragHandle) keeps its place and look; its settings button sits just above
	// the frame's top-right corner, shown as the name bar's is.
	if (!HudElementSettingsBox || !HudDragHandle)
	{
		return;
	}
	const bool bSettings = HudDragHandle->GetVisibility() == ESlateVisibility::Visible && TakesElementAppearance() &&
		UAcEditHudDomain::IsEditingIn(GetWorld());
	const ESlateVisibility Wanted = bSettings ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
	if (HudElementSettingsBox->GetVisibility() != Wanted)
	{
		HudElementSettingsBox->SetVisibility(Wanted);
	}
	FBox2D Frame(ForceInit);
	UOverlaySlot* SettingsSlot = Cast<UOverlaySlot>(HudElementSettingsBox->Slot);
	if (SettingsSlot && GetFrameCanvasRect(Frame))
	{
		// No higher than the canvas's top, as the name bar (over the frame's top edge when there is less room). The
		// padding is in the frame's own units, which its element scale (ADR 0046 P5-3) enlarges on the canvas.
		const float Scale = FMath::Max(0.01f, static_cast<float>(AppliedElementScale));
		const float Above = GAcEditHudNameBarMinHeight + GAcEditHudNameBarGap;
		const float Outside = -FMath::Min(Above, FMath::Max(0.0f, static_cast<float>(Frame.Min.Y)) / Scale);
		AcSetOverlaySlot(*SettingsSlot, HAlign_Right, VAlign_Top, FMargin(-Above, Outside, 0.0f, 0.0f));
	}
}

void UAcHudPanel::SyncEditHudNameBar(const FVector2D& CanvasSize)
{
	USizeBox* HandleBox = Cast<USizeBox>(HudDragHandle.Get());
	if (!HudDragHandleText || !HandleBox)
	{
		SyncAuthoredHandleSettings();
		return;
	}
	const bool bShown = HandleBox->GetVisibility() == ESlateVisibility::Visible;
	const bool bSettings = bShown && HudElementSettingsBox && TakesElementAppearance() &&
		UAcEditHudDomain::IsEditingIn(GetWorld());
	if (HudElementSettingsBox)
	{
		const ESlateVisibility Wanted = bSettings ? ESlateVisibility::Visible : ESlateVisibility::Collapsed;
		if (HudElementSettingsBox->GetVisibility() != Wanted)
		{
			HudElementSettingsBox->SetVisibility(Wanted);
		}
	}
	if (!bShown)
	{
		return;
	}
	// The words: the name a player reads, and "(hidden)" on a hidden element's placeholder (ADR 0046 P5-3).
	const FText Name = AcUiPanels::GetDisplayName(GetHudPanelId());
	const FText Words = IsElementHidden()
		? FText::Format(NSLOCTEXT("MattekarEditHud", "HiddenElementName", "{0} (hidden)"), Name) : Name;
	if (!HudDragHandleText->GetText().EqualTo(Words))
	{
		HudDragHandleText->SetText(Words);
	}
	// Its size from the words at the current Text Scale (the layout check reads the box's overrides).
	const FSlateFontInfo Font = AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	FVector2D TextSize(Words.ToString().Len() * 7.0, 14.0);
	if (FSlateApplication::IsInitialized())
	{
		TextSize = FVector2D(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Words.ToString(), Font));
	}
	const float Width = FMath::Max(GAcEditHudNameBarMinWidth, FMath::CeilToFloat(TextSize.X + GAcEditHudNameBarPaddingX * 2.0f));
	const float Height = FMath::Max(GAcEditHudNameBarMinHeight, FMath::CeilToFloat(TextSize.Y + GAcEditHudNameBarPaddingY * 2.0f));
	if (!FMath::IsNearlyEqual(HandleBox->GetWidthOverride(), Width) || !FMath::IsNearlyEqual(HandleBox->GetHeightOverride(), Height))
	{
		HandleBox->SetWidthOverride(Width);
		HandleBox->SetHeightOverride(Height);
	}
	if (HudElementSettingsBox && !FMath::IsNearlyEqual(HudElementSettingsBox->GetHeightOverride(), Height))
	{
		HudElementSettingsBox->SetHeightOverride(Height);
	}
	// #2584: the resize grip, at least as tall as the bar; a top-right one joins the bar's row above the frame.
	const bool bGripShown = HudResizeHandle && HudResizeHandle->GetVisibility() == ESlateVisibility::Visible;
	const float GripSize = bGripShown ? SyncHudResizeGripSize(Height) : 0.0f;
	const float GripRow = bGripShown && GetResizeCorner() == EAcHudResizeCorner::TopRight
		? GripSize + GAcEditHudSettingsGap : 0.0f;
	// Its side: above the frame and from its left edge. With less room above than the bar's height (an element at the
	// top edge), it rises only to the canvas's top and covers the frame's top by the rest; from the right edge when it
	// would run off the canvas on the right (the link status dot).
	FBox2D Frame(ForceInit);
	if (!GetFrameCanvasRect(Frame) || CanvasSize.X <= 1.0 || CanvasSize.Y <= 1.0)
	{
		return;
	}
	const float SettingsWidth = bSettings && HudElementSettingsBox
		? FMath::Max(Height, static_cast<float>(HudElementSettingsBox->GetDesiredSize().X)) + GAcEditHudSettingsGap : 0.0f;
	// The frame's rect is on the canvas, scaled; the bar's sizes and padding are in the frame's own units (P5-3 scale).
	const float Scale = FMath::Max(0.01f, static_cast<float>(AppliedElementScale));
	const double Span = (Width + SettingsWidth + GripRow) * Scale;
	const bool bRight = Frame.Min.X + Span > CanvasSize.X && Frame.Max.X - Span >= 0.0;
	const EHorizontalAlignment Horizontal = bRight ? HAlign_Right : HAlign_Left;
	const EVerticalAlignment Vertical = VAlign_Top;
	const float Outside = -FMath::Min(Height + GAcEditHudNameBarGap, FMath::Max(0.0f, static_cast<float>(Frame.Min.Y)) / Scale);
	// The far side's negative padding lets the bar run past a frame narrower than it (the link status dot).
	const float Reach = -(Width + SettingsWidth + GripRow + GAcEditHudNameBarMinHeight);
	const auto SidePadding = [bRight, Outside, Reach](float Inset)
	{
		return FMargin(bRight ? Reach : Inset, Outside, bRight ? Inset : Reach, 0.0f);
	};
	// From its edge: the name bar, then the settings button (on the right, the grip, then the button, are at the edge).
	if (UOverlaySlot* HandleSlot = Cast<UOverlaySlot>(HandleBox->Slot))
	{
		AcSetOverlaySlot(*HandleSlot, Horizontal, Vertical, SidePadding(bRight ? SettingsWidth + GripRow : 0.0f));
	}
	if (UOverlaySlot* SettingsSlot = HudElementSettingsBox ? Cast<UOverlaySlot>(HudElementSettingsBox->Slot) : nullptr)
	{
		AcSetOverlaySlot(*SettingsSlot, Horizontal, Vertical, SidePadding(bRight ? GripRow : Width + GAcEditHudSettingsGap));
	}
	if (bGripShown)
	{
		PlaceHudResizeGrip(Frame, CanvasSize, GripSize, Width + SettingsWidth, Outside + Height + GAcEditHudNameBarGap, bRight);
	}
}

void UAcHudPanel::PlaceHudResizeGrip(const FBox2D& Frame, const FVector2D& CanvasSize, float GripSize,
	float NameRowWidth, float NameRowBottom, bool bRight)
{
	UOverlaySlot* GripSlot = HudResizeHandle ? Cast<UOverlaySlot>(HudResizeHandle->Slot) : nullptr;
	if (!GripSlot)
	{
		return;
	}
	if (GetResizeCorner() != EAcHudResizeCorner::TopRight)
	{
		// Chat's grip keeps its place: inside the frame's bottom-right corner.
		AcSetOverlaySlot(*GripSlot, HAlign_Right, VAlign_Bottom, FMargin(0.0f));
		return;
	}
	// The overlay is the whole frame (the padding around the slot area is inside it), in the frame's own units.
	const float Scale = FMath::Max(0.01f, static_cast<float>(AppliedElementScale));
	const float FrameWidth = static_cast<float>(Frame.GetSize().X) / Scale;
	const float Gap = GAcEditHudSettingsGap;
	float Left = 0.0f;
	float Top = 0.0f;
	if (static_cast<float>(Frame.Min.Y) / Scale >= GripSize + GAcEditHudNameBarGap)
	{
		// Above the frame, its bottom on the name bar's: at the frame's right edge, or past the name bar and its settings
		// button when the frame is narrower than them (on a right-aligned row the grip is at the edge, before them).
		Top = -(GripSize + GAcEditHudNameBarGap);
		Left = bRight ? FrameWidth - GripSize : FMath::Max(FrameWidth - GripSize, NameRowWidth + Gap);
	}
	else
	{
		// No room above (an element at the canvas's top): beside the frame, right of it (else left of it), under the name
		// bar's row, so it is never over a slot or the name bar.
		Top = FMath::Max(0.0f, NameRowBottom);
		const bool bRoomRight = Frame.Max.X + (Gap + GripSize) * Scale <= CanvasSize.X;
		Left = bRoomRight ? FrameWidth + Gap : -(GripSize + Gap);
	}
	// The far sides' negative padding keeps the grip out of the frame's desired size (it must never hold a resize).
	AcSetOverlaySlot(*GripSlot, HAlign_Left, VAlign_Top, FMargin(Left, Top, -(Left + GripSize), -(Top + GripSize)));
}

void UAcHudPanel::SetHudDragHandle(UWidget* InDragHandle)
{
	if (HudDragHandle != nullptr && HudDragHandle != InDragHandle)
	{
		UnregisterHudPointerBlocker(HudDragHandle);
	}
	HudDragHandle = InDragHandle;
	bAppliedLayoutMode = false;
	ApplyHudLayoutMode(IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled());
}

bool UAcHudPanel::IsPointerOverShownFrame(const FVector2D& ScreenPosition) const
{
	return IsEffectivelyShown() && HudLayoutRoot && HudLayoutRoot->IsVisible() &&
		HudLayoutRoot->GetCachedGeometry().IsUnderLocation(ScreenPosition);
}

void UAcHudPanel::SetHudLayoutRoot(UWidget* InLayoutRoot)
{
	if (HudLayoutRoot == InLayoutRoot)
	{
		return;
	}
	if (HudLayoutRoot != nullptr)
	{
		UnregisterHudPointerBlocker(HudLayoutRoot);
	}
	CancelLayoutDrag();
	HudLayoutRoot = InLayoutRoot;
	bCapturedDefaultLayout = false;
	bAppliedSavedLayout = false;
	CaptureDefaultLayout();
	ApplyHudLayoutMode(IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled());
}

void UAcHudPanel::SetHudResizableRoot(USizeBox* InResizableRoot, FVector2D InMinimumSize)
{
	if (HudResizableRoot == InResizableRoot)
	{
		return;
	}
	HudResizableRoot = InResizableRoot;
	ResizeMinimumSize = InMinimumSize.ComponentMax(FVector2D(1.0f, 1.0f));
	bCapturedDefaultResizableSize = false;
	CaptureDefaultLayout();
	if (HudResizableRoot != nullptr)
	{
		// The profile was applied before this panel built its resizable frame.
		ApplyProfileResizableSize();
	}
	bAppliedLayoutMode = false;
	ApplyHudLayoutMode(IsHudLayoutUnlocked() || IsLayoutInteractionAlwaysEnabled());
}

bool UAcHudPanel::SetHudLayoutScreenPosition(FVector2D ScreenPosition, bool bRecord)
{
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return false;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D ParentSize = ParentGeometry.GetLocalSize();
	if (ParentSize.X <= 1.0f || ParentSize.Y <= 1.0f || GetLaidOutFrameSize().X <= 1.0f || GetLaidOutFrameSize().Y <= 1.0f)
	{
		return false;
	}
	// A docked frame takes its own size back first, so its centre is measured at that size (#2207).
	EndDockedPlacement(EAcHudDockEnd::Released);
	const FVector2D PanelSize = GetLaidOutFrameSize();
	const FVector2D Pointer = ParentGeometry.AbsoluteToLocal(ScreenPosition);
	const FVector2D MaxPosition(FMath::Max(0.0f, ParentSize.X - PanelSize.X),
		FMath::Max(0.0f, ParentSize.Y - PanelSize.Y));
	const FVector2D Position(FMath::Clamp(Pointer.X, 0.0f, MaxPosition.X),
		FMath::Clamp(Pointer.Y, 0.0f, MaxPosition.Y));
	SavedLayoutAnchor = FVector2D(
		FMath::Clamp((Position.X + PanelSize.X * 0.5f) / ParentSize.X, 0.0f, 1.0f),
		FMath::Clamp((Position.Y + PanelSize.Y * 0.5f) / ParentSize.Y, 0.0f, 1.0f));
	bHasSavedLayoutAnchor = true;
	DefaultPlacementCascade = INDEX_NONE;
	PlacementOrigin = EAcHudPlacementOrigin::Player;
	ApplyViewportRelativeLayout();
	if (bRecord)
	{
		PersistLayout(UAcUiWindowManager::IsDockGuest(GetHudPanelId()));
	}
	return true;
}

void UAcHudPanel::ApplyHudLayoutMode(bool bUnlocked)
{
	bAppliedLayoutMode = true;
	bLastLayoutUnlocked = bUnlocked;
	bLastResizeOffered = IsResizeOffered();
	const bool bResizeShown = bUnlocked && bLastResizeOffered;
	if (HudDragHandle != nullptr)
	{
		HudDragHandle->SetIsEnabled(bUnlocked);
		HudDragHandle->SetVisibility(bUnlocked ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
	}
	if (HudElementSettingsBox != nullptr && !bUnlocked)
	{
		// Shown again by SyncEditHudNameBar, in Edit HUD only.
		HudElementSettingsBox->SetVisibility(ESlateVisibility::Collapsed);
	}
	if (HudResizeHandle != nullptr)
	{
		HudResizeHandle->SetIsEnabled(bResizeShown);
		HudResizeHandle->SetVisibility(bResizeShown ? ESlateVisibility::Visible
			: ESlateVisibility::Collapsed);
	}
	if (WindowFrame != nullptr)
	{
		// The frame draws the grip itself (RebuildWidget injects none into a framed panel).
		WindowFrame->SetShowResizeGrip(bResizeShown && HudResizableRoot != nullptr);
	}
	if (HudLayoutRoot != nullptr)
	{
		UpdateHudPointerBlockers();
		if (!bUnlocked || !IsEffectivelyShown()) CancelLayoutDrag();
	}
}

void UAcHudPanel::UpdateHudPointerBlockers()
{
	// The injected name bar and settings button sit above the frame (RebuildWidget), outside the frame's rect,
	// so they block world presses themselves; a collapsed (locked) one never blocks, and neither does an element
	// the profile hides (ADR 0046 P5-3), whose frame is collapsed.
	const bool bShown = IsEffectivelyShown() && !IsElementCollapsed();
	// #2584: a top-right resize grip sits above the frame too.
	for (UWidget* Blocker : {HudLayoutRoot.Get(), HudDragHandle.Get(), static_cast<UWidget*>(HudElementSettingsBox.Get()),
		HudResizeHandle.Get()})
	{
		if (Blocker == nullptr)
		{
			continue;
		}
		const bool bOptional = Blocker == HudElementSettingsBox || Blocker == HudResizeHandle;
		if (bShown && (!bOptional || Blocker->GetVisibility() != ESlateVisibility::Collapsed))
		{
			RegisterHudPointerBlocker(Blocker);
		}
		else
		{
			UnregisterHudPointerBlocker(Blocker);
		}
	}
}

void UAcHudPanel::ResolveHudLayoutRoot()
{
	if (HudLayoutRoot != nullptr || WidgetTree == nullptr || WidgetTree->RootWidget == nullptr || !TakesHudLayout())
	{
		return;
	}
	if (UPanelWidget* RootPanel = Cast<UPanelWidget>(WidgetTree->RootWidget))
	{
		if (RootPanel->GetChildrenCount() == 1)
		{
			SetHudLayoutRoot(RootPanel->GetChildAt(0));
		}
	}
}

void UAcHudPanel::CaptureDefaultLayout()
{
	if (HudResizableRoot != nullptr && !bCapturedDefaultResizableSize && RestoresResizableSizeOnLayoutReset())
	{
		DefaultResizableSize = FVector2D(HudResizableRoot->GetWidthOverride(),
			HudResizableRoot->GetHeightOverride());
		bCapturedDefaultResizableSize = DefaultResizableSize.X > 0.0f && DefaultResizableSize.Y > 0.0f;
	}
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot ? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (CanvasSlot == nullptr || bCapturedDefaultLayout)
	{
		return;
	}
	DefaultAnchors = CanvasSlot->GetAnchors();
	DefaultOffsets = CanvasSlot->GetOffsets();
	DefaultAlignment = CanvasSlot->GetAlignment();
	bDefaultAutoSize = CanvasSlot->GetAutoSize();
	bCapturedDefaultLayout = true;
}

void UAcHudPanel::ApplyLayoutEntry(const FAcLayoutEntry* Entry)
{
	// A profile switch or reset lands on the placement it names, never on a half-finished drag
	// or a default placement that was still waiting for a tick.
	CancelLayoutDrag();
	PendingPlacementCascade = INDEX_NONE;
	DefaultPlacementCascade = INDEX_NONE;
	bAppliedSavedLayout = true;
	ApplyElementLook(Entry);
	// A docked frame lands on the profile's place too; docking places it again on its next tick
	// unless the profile names the player's place for it.
	bDockPlaced = false;
	bFreedFromDock = false;
	PlacementOrigin = Entry != nullptr && Entry->bHasAnchor ? EAcHudPlacementOrigin::Saved
		: EAcHudPlacementOrigin::Authored;
	if (Entry == nullptr || !Entry->bHasAnchor)
	{
		// The authored layout (RestoreDefaultLayout keeps the Map's self-chosen size).
		RestoreDefaultLayout();
		bSavedDetached = false;
		bAppliedSavedLayout = true;
		ProfileLayoutSize = Entry != nullptr && Entry->bHasSize ? Entry->Size : FVector2D::ZeroVector;
	}
	else
	{
		SavedLayoutAnchor = FVector2D(FMath::Clamp(Entry->Anchor.X, 0.0, 1.0),
			FMath::Clamp(Entry->Anchor.Y, 0.0, 1.0));
		bHasSavedLayoutAnchor = true;
		ProfileLayoutAnchor = SavedLayoutAnchor;
		bHasProfileLayoutAnchor = true;
		bSavedDetached = Entry->bHasDetached && Entry->bDetached;
		ProfileLayoutSize = Entry->bHasSize ? Entry->Size : FVector2D::ZeroVector;
		if (HudResizableRoot != nullptr && !Entry->bHasSize && bCapturedDefaultResizableSize)
		{
			HudResizableRoot->SetWidthOverride(DefaultResizableSize.X);
			HudResizableRoot->SetHeightOverride(DefaultResizableSize.Y);
		}
	}
	if (HudResizableRoot != nullptr)
	{
		ApplyProfileResizableSize();
	}
}

void UAcHudPanel::ApplyProfileResizableSize()
{
	// #2660: a panel that keeps its own measure (the experience bar's share of the viewport) takes it, size or none.
	if (TakeProfileResizableSize(ProfileLayoutSize) || ProfileLayoutSize.X <= 0.0f || ProfileLayoutSize.Y <= 0.0f)
	{
		return;
	}
	// At least the minimum, and (#2528) rounded on read as a resize would leave it: a slot bar's whole slots.
	const FVector2D Size = SnapResizeSize(ProfileLayoutSize.ComponentMax(ResizeMinimumSize),
		FVector2D(TNumericLimits<double>::Max()));
	HudResizableRoot->SetWidthOverride(Size.X);
	HudResizableRoot->SetHeightOverride(Size.Y);
}

void UAcHudPanel::ApplyElementLook(const FAcLayoutEntry* Entry)
{
	// ADR 0046 P5-3: the element's look, as read; ApplyElementAppearance applies it clamped each tick.
	bElementHidden = Entry && Entry->bHasVisible && !Entry->bVisible;
	ElementScale = Entry && Entry->bHasScale ? Entry->Scale : 1.0;
	ElementOpacity = Entry && Entry->bHasOpacity ? Entry->Opacity : 1.0;
	// #2402: the element's options, as read; the panel restyles only on a change.
	TMap<FString, FString> OptionValues;
	if (Entry)
	{
		for (const TPair<FString, TSharedPtr<FJsonValue>>& Member : Entry->Options->Values)
		{
			if (Member.Value.IsValid() && Member.Value->Type == EJson::String)
			{
				OptionValues.Add(Member.Key, Member.Value->AsString());
			}
		}
	}
	if (!OptionValues.OrderIndependentCompareEqual(ElementOptionValues))
	{
		ElementOptionValues = MoveTemp(OptionValues);
		OnElementOptionsChanged();
	}
}

int32 UAcHudPanel::GetElementOptionChoice(const FString& Key) const
{
	TArray<FAcHudElementOption> Options;
	GetElementOptions(Options);
	const FAcHudElementOption* Option = Options.FindByPredicate(
		[&Key](const FAcHudElementOption& Candidate) { return Candidate.Key == Key; });
	if (!Option)
	{
		return INDEX_NONE;
	}
	const FString* Value = ElementOptionValues.Find(Key);
	const int32 Choice = Value ? Option->Choices.IndexOfByPredicate([Value](const FAcHudElementChoice& Candidate)
		{
			return Candidate.Value.Equals(*Value, ESearchCase::IgnoreCase);
		}) : INDEX_NONE;
	// Absent or a value this build does not know: the default.
	return FMath::Max(0, Choice);
}

void UAcHudPanel::RequestDefaultPlacement(int32 CascadeIndex)
{
	PendingPlacementCascade = FMath::Max(0, CascadeIndex);
}

bool UAcHudPanel::HasSessionPlacement() const
{
	return bHasSavedLayoutAnchor || PendingPlacementCascade != INDEX_NONE;
}

void UAcHudPanel::ResolveDefaultPlacement(const FVector2D& CanvasSize)
{
	if (HudLayoutRoot == nullptr)
	{
		return;
	}
	// The canvas fills the panel; before its first paint only the panel's own size is known.
	FVector2D ParentSize = HudLayoutRoot->GetParent() != nullptr
		? FVector2D(HudLayoutRoot->GetParent()->GetCachedGeometry().GetLocalSize()) : FVector2D::ZeroVector;
	if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0)
	{
		ParentSize = CanvasSize;
	}
	// A window still at its default placement is placed again for a new viewport size (a
	// resolution or UI Scale change), rather than carrying the old viewport's anchor over.
	if (PendingPlacementCascade == INDEX_NONE && DefaultPlacementCascade != INDEX_NONE &&
		!bDraggingLayout && !bResizingLayout && ParentSize.X > 1.0 && ParentSize.Y > 1.0 &&
		!ParentSize.Equals(DefaultPlacementCanvas, 0.5))
	{
		PendingPlacementCascade = DefaultPlacementCascade;
	}
	if (PendingPlacementCascade == INDEX_NONE)
	{
		return;
	}
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot);
	if (CanvasSlot == nullptr)
	{
		PendingPlacementCascade = INDEX_NONE;
		return;
	}
	FVector2D FrameSize = FVector2D(HudLayoutRoot->GetDesiredSize());
	if (FrameSize.X <= 1.0 || FrameSize.Y <= 1.0)
	{
		HudLayoutRoot->ForceLayoutPrepass();
		FrameSize = FVector2D(HudLayoutRoot->GetDesiredSize());
	}
	if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0 || FrameSize.X <= 1.0 || FrameSize.Y <= 1.0)
	{
		return;
	}
	PlacementOrigin = EAcHudPlacementOrigin::Default;
	// Against the open windows already at a default placement (the window manager that presented
	// this panel knows them), so a later window never covers their title bars.
	const UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	const FVector2D TopLeft = WindowManager != nullptr
		? WindowManager->ComputeWindowCascadeTopLeft(*this, ParentSize, FrameSize, PendingPlacementCascade)
		: UAcUiWindowManager::ComputeDefaultWindowTopLeft(ParentSize, FrameSize, PendingPlacementCascade);
	DefaultPlacementCascade = PendingPlacementCascade;
	DefaultPlacementCanvas = ParentSize;
	DefaultPlacementSize = FrameSize;
	PendingPlacementCascade = INDEX_NONE;
	const FVector2D Centre = TopLeft + FrameSize * 0.5;
	// The same centre anchor a drag records, so the window keeps its place across resolutions;
	// set on the slot directly because the frame may not have been laid out yet.
	SavedLayoutAnchor = FVector2D(FMath::Clamp(Centre.X / ParentSize.X, 0.0, 1.0),
		FMath::Clamp(Centre.Y / ParentSize.Y, 0.0, 1.0));
	bHasSavedLayoutAnchor = true;
	CanvasSlot->SetAnchors(FAnchors(SavedLayoutAnchor.X, SavedLayoutAnchor.Y));
	CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	CanvasSlot->SetAutoSize(true);
	CanvasSlot->SetPosition(FVector2D::ZeroVector);
}

void UAcHudPanel::ApplyHudZoneDefault(const FVector2D& CanvasSize)
{
	if (PlacementOrigin != EAcHudPlacementOrigin::Authored || bHasSavedLayoutAnchor || bDraggingLayout ||
		bResizingLayout || bDockPlaced || HudLayoutRoot == nullptr)
	{
		return;
	}
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot);
	if (CanvasSlot == nullptr)
	{
		return;
	}
	// The canvas fills the panel; before its first paint only the panel's own size is known.
	FVector2D ParentSize = HudLayoutRoot->GetParent() != nullptr
		? FVector2D(HudLayoutRoot->GetParent()->GetCachedGeometry().GetLocalSize()) : FVector2D::ZeroVector;
	if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0)
	{
		ParentSize = CanvasSize;
	}
	if (ParentSize.X > 1.0 && ParentSize.Y > 1.0)
	{
		// By id, so a mod's skin (a subclass with its own tree) takes its zone too; for the HUD's options (#2402).
		AcUiHudZones::ApplySlot(*CanvasSlot, GetHudPanelId(), ParentSize, GetHudZoneOptions());
	}
}

void UAcHudPanel::ApplyViewportRelativeLayout(const FVector2D& CanvasSize)
{
	// A docked frame is placed by docking and never clamped (ApplyDockedPlacement).
	if (bDockPlaced || !bHasSavedLayoutAnchor || HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return;
	}
	UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot);
	if (CanvasSlot == nullptr)
	{
		return;
	}
	// #2535: a window's first open is its canvas's first paint, which has no geometry yet. The canvas fills the
	// panel, so the panel's own size this tick stands in, and a frame never laid out is measured now: the saved
	// place applies on that first paint, not a frame later (a window first painted at its authored slot).
	FVector2D ParentSize = HudLayoutRoot->GetParent()->GetCachedGeometry().GetLocalSize();
	if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0)
	{
		ParentSize = CanvasSize;
	}
	FVector2D PanelSize = GetLaidOutFrameSize();
	if ((PanelSize.X <= 1.0 || PanelSize.Y <= 1.0) && HudLayoutRoot->GetVisibility() != ESlateVisibility::Collapsed)
	{
		HudLayoutRoot->ForceLayoutPrepass();
		PanelSize = GetLaidOutFrameSize();
	}
	if (ParentSize.X <= 1.0f || ParentSize.Y <= 1.0f || PanelSize.X <= 1.0f || PanelSize.Y <= 1.0f)
	{
		return;
	}
	// Kept on the viewport; one taller than the viewport keeps its title bar on it (#1921).
	const FVector2D Center = AcUiClampSavedCentre(SavedLayoutAnchor, ParentSize, PanelSize);
	const FVector2D ViewportAnchor(Center.X / ParentSize.X, Center.Y / ParentSize.Y);
	CanvasSlot->SetAnchors(FAnchors(ViewportAnchor.X, ViewportAnchor.Y));
	CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	CanvasSlot->SetAutoSize(true);
	CanvasSlot->SetPosition(FVector2D::ZeroVector);
}

void UAcHudPanel::RestoreDefaultLayout()
{
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot ? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (CanvasSlot != nullptr && bCapturedDefaultLayout)
	{
		CanvasSlot->SetAnchors(DefaultAnchors);
		CanvasSlot->SetOffsets(DefaultOffsets);
		CanvasSlot->SetAlignment(DefaultAlignment);
		CanvasSlot->SetAutoSize(bDefaultAutoSize);
	}
	if (HudResizableRoot != nullptr && bCapturedDefaultResizableSize)
	{
		HudResizableRoot->SetWidthOverride(DefaultResizableSize.X);
		HudResizableRoot->SetHeightOverride(DefaultResizableSize.Y);
	}
	bAppliedSavedLayout = false;
	bHasSavedLayoutAnchor = false;
	bHasProfileLayoutAnchor = false;
	DefaultPlacementCascade = INDEX_NONE;
	bDockPlaced = false;
	PlacementOrigin = EAcHudPlacementOrigin::Authored;
}

bool UAcHudPanel::GetFrameCanvasRect(FBox2D& OutRect) const
{
	OutRect = FBox2D(ForceInit);
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return false;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FGeometry& FrameGeometry = HudLayoutRoot->GetCachedGeometry();
	const FVector2D Size = FVector2D(FrameGeometry.GetLocalSize());
	if (Size.X <= 1.0 || Size.Y <= 1.0 || ParentGeometry.GetLocalSize().X <= 1.0f)
	{
		return false;
	}
	// The painted frame (ADR 0046 P5-3): the render transform moves its top-left and scales its size.
	const FVector2D Position = FVector2D(ParentGeometry.AbsoluteToLocal(FrameGeometry.GetAbsolutePosition()));
	OutRect = FBox2D(Position, Position + Size * AppliedElementScale);
	return true;
}

FVector2D UAcHudPanel::GetLaidOutFrameSize() const
{
	if (HudLayoutRoot == nullptr)
	{
		return FVector2D::ZeroVector;
	}
	// The size it paints at: a scaled HUD element (ADR 0046 P5-3) is clamped and dragged by its scaled frame.
	const FVector2D Desired = FVector2D(HudLayoutRoot->GetDesiredSize());
	return (Desired.X > 1.0 && Desired.Y > 1.0 ? Desired : FVector2D(HudLayoutRoot->GetCachedGeometry().GetLocalSize())) *
		GetElementScale();
}

void UAcHudPanel::RemeasureFrame()
{
	if (HudLayoutRoot != nullptr && HudLayoutRoot->GetCachedWidget().IsValid())
	{
		HudLayoutRoot->ForceLayoutPrepass();
	}
}

bool UAcHudPanel::GetSavedLayoutAnchor(FVector2D& OutAnchor) const
{
	OutAnchor = SavedLayoutAnchor;
	return bHasSavedLayoutAnchor;
}

FVector2D UAcHudPanel::GetDockOwnSize() const
{
	if (bDockPlaced && DockOwnSize.X > 1.0 && DockOwnSize.Y > 1.0)
	{
		return DockOwnSize;
	}
	if (HudResizableRoot != nullptr && HudResizableRoot->GetWidthOverride() > 1.0f &&
		HudResizableRoot->GetHeightOverride() > 1.0f)
	{
		return FVector2D(HudResizableRoot->GetWidthOverride(), HudResizableRoot->GetHeightOverride());
	}
	return HudLayoutRoot != nullptr ? FVector2D(HudLayoutRoot->GetDesiredSize()) : FVector2D::ZeroVector;
}

bool UAcHudPanel::ComputeUndockedRect(const FVector2D& CanvasSize, FBox2D& OutRect) const
{
	const FVector2D Size = GetDockOwnSize();
	if (Size.X <= 1.0 || Size.Y <= 1.0 || CanvasSize.X <= 1.0 || CanvasSize.Y <= 1.0)
	{
		return false;
	}
	FVector2D TopLeft;
	if (bHasProfileLayoutAnchor)
	{
		// The saved centre anchor, kept on the canvas as ApplyViewportRelativeLayout keeps it.
		TopLeft = AcUiClampSavedCentre(ProfileLayoutAnchor, CanvasSize, Size) - Size * 0.5;
	}
	else if (bCapturedDefaultLayout && DefaultAnchors.Minimum == DefaultAnchors.Maximum)
	{
		// The authored slot: a point anchor, the slot's position from it, and its alignment.
		TopLeft = FVector2D(DefaultAnchors.Minimum) * CanvasSize + FVector2D(DefaultOffsets.Left, DefaultOffsets.Top) -
			DefaultAlignment * Size;
	}
	else
	{
		return false;
	}
	OutRect = FBox2D(TopLeft, TopLeft + Size);
	return true;
}

bool UAcHudPanel::ResolveDockedPlacement(const FVector2D& CanvasSize)
{
	// The player's drag or resize owns the frame until it ends: one that took a docked frame ended
	// its docked placement when it first moved, and a docked guest's own resize (a session size)
	// keeps it docked while the grip moves it.
	if (bDraggingLayout || bResizingLayout)
	{
		return bDockPlaced;
	}
	UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	FAcUiDockPlacement Placement;
	if (WindowManager != nullptr && CanvasSize.X > 1.0 && CanvasSize.Y > 1.0 &&
		WindowManager->ResolveDockedPlacement(*this, CanvasSize, Placement))
	{
		ApplyDockedPlacement(Placement.Rect, Placement.bGuest, CanvasSize);
		return bDockPlaced;
	}
	// No longer docked: where it is (a host its group left, a guest whose host the player closed), or
	// its authored place (no room to dock).
	EndDockedPlacement(Placement.bEndInPlace ? EAcHudDockEnd::InPlace : EAcHudDockEnd::Restore);
	return false;
}

void UAcHudPanel::ApplyDockedPlacement(const FBox2D& Rect, bool bGuest, const FVector2D& CanvasSize)
{
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot != nullptr ? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	const FVector2D Size = Rect.GetSize();
	if (CanvasSlot == nullptr || Size.X <= 1.0 || Size.Y <= 1.0)
	{
		return;
	}
	if (!bDockPlaced)
	{
		DockOwnSize = GetDockOwnSize();
		bDockPlaced = true;
	}
	bDockGuest = bGuest;
	bFreedFromDock = false;
	DockedRect = Rect;
	DockedCanvas = CanvasSize;
	PlacementOrigin = EAcHudPlacementOrigin::Docked;
	PendingPlacementCascade = INDEX_NONE;
	DefaultPlacementCascade = INDEX_NONE;
	bHasSavedLayoutAnchor = false;
	if (HudResizableRoot != nullptr)
	{
		bool bResized = false;
		if (!FMath::IsNearlyEqual(HudResizableRoot->GetWidthOverride(), static_cast<float>(Size.X), 0.01f))
		{
			HudResizableRoot->SetWidthOverride(static_cast<float>(Size.X));
			bResized = true;
		}
		if (!FMath::IsNearlyEqual(HudResizableRoot->GetHeightOverride(), static_cast<float>(Size.Y), 0.01f))
		{
			HudResizableRoot->SetHeightOverride(static_cast<float>(Size.Y));
			bResized = true;
		}
		if (bResized)
		{
			RemeasureFrame();
		}
	}
	// An absolute position from the canvas's top-left (a point anchor at 0,0), so the seam is exact:
	// a guest by the corner it shares with its host's edge, a host by its top-left. Set on a change only.
	const FAnchors Anchors(0.0f, 0.0f);
	const FVector2D Alignment = bGuest ? FVector2D(1.0, 0.0) : FVector2D::ZeroVector;
	const FVector2D Position = bGuest ? FVector2D(Rect.Max.X, Rect.Min.Y) : Rect.Min;
	if (CanvasSlot->GetAnchors() != Anchors)
	{
		CanvasSlot->SetAnchors(Anchors);
	}
	if (!CanvasSlot->GetAlignment().Equals(Alignment, 0.0001))
	{
		CanvasSlot->SetAlignment(Alignment);
	}
	if (!CanvasSlot->GetAutoSize())
	{
		CanvasSlot->SetAutoSize(true);
	}
	if (!CanvasSlot->GetPosition().Equals(Position, 0.001))
	{
		CanvasSlot->SetPosition(Position);
	}
}

void UAcHudPanel::EndDockedPlacement(EAcHudDockEnd End)
{
	if (!bDockPlaced)
	{
		return;
	}
	bDockPlaced = false;
	const FVector2D Own = DockOwnSize.X > 1.0 && DockOwnSize.Y > 1.0 ? DockOwnSize : DockedRect.GetSize();
	if (HudResizableRoot != nullptr && Own.X > 1.0 && Own.Y > 1.0)
	{
		HudResizableRoot->SetWidthOverride(static_cast<float>(Own.X));
		HudResizableRoot->SetHeightOverride(static_cast<float>(Own.Y));
		// It takes its own size back now: what lays it out next (a drag's frame, the centre anchor below)
		// measures that size, not the shrunk one last painted.
		RemeasureFrame();
	}
	if (End == EAcHudDockEnd::Released)
	{
		return;
	}
	if (End == EAcHudDockEnd::Restore && bHasProfileLayoutAnchor)
	{
		// Where the profile places it: a contextual window's saved place that docking does not use
		// (an anchor without `detached`) is kept, and applies whenever docking does not place it.
		SavedLayoutAnchor = ProfileLayoutAnchor;
		bHasSavedLayoutAnchor = true;
		PlacementOrigin = EAcHudPlacementOrigin::Saved;
		ApplyViewportRelativeLayout();
		return;
	}
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot != nullptr ? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (End == EAcHudDockEnd::InPlace && CanvasSlot != nullptr && DockedCanvas.X > 1.0 && DockedCanvas.Y > 1.0)
	{
		// Where it was, its top-left kept: a centre anchor for this session, never saved.
		const FVector2D Centre = DockedRect.Min + Own * 0.5;
		SavedLayoutAnchor = FVector2D(FMath::Clamp(Centre.X / DockedCanvas.X, 0.0, 1.0),
			FMath::Clamp(Centre.Y / DockedCanvas.Y, 0.0, 1.0));
		bHasSavedLayoutAnchor = true;
		CanvasSlot->SetAnchors(FAnchors(SavedLayoutAnchor.X, SavedLayoutAnchor.Y));
		CanvasSlot->SetAlignment(FVector2D(0.5f, 0.5f));
		CanvasSlot->SetAutoSize(true);
		CanvasSlot->SetPosition(FVector2D::ZeroVector);
		return;
	}
	if (CanvasSlot != nullptr && bCapturedDefaultLayout)
	{
		CanvasSlot->SetAnchors(DefaultAnchors);
		CanvasSlot->SetOffsets(DefaultOffsets);
		CanvasSlot->SetAlignment(DefaultAlignment);
		CanvasSlot->SetAutoSize(bDefaultAutoSize);
	}
	bHasSavedLayoutAnchor = false;
	PlacementOrigin = EAcHudPlacementOrigin::Authored;
}

bool UAcHudPanel::FreeDockedInPlace()
{
	if (!bDockPlaced)
	{
		return false;
	}
	EndDockedPlacement(EAcHudDockEnd::InPlace);
	DefaultPlacementCascade = INDEX_NONE;
	PlacementOrigin = EAcHudPlacementOrigin::Player;
	bFreedFromDock = true;
	return true;
}

bool UAcHudPanel::IsDockSeamSlackAt(const UWidget& Blocker, const FVector2D& ScreenPosition) const
{
	if (DockSeamSlack.IsEmpty() || &Blocker != HudLayoutRoot.Get())
	{
		return false;
	}
	const FVector2D Local = FVector2D(HudLayoutRoot->GetCachedGeometry().AbsoluteToLocal(ScreenPosition));
	return DockSeamSlack.ContainsByPredicate([&Local](const FBox2D& Slack) { return Slack.IsInsideOrOn(Local); });
}

void UAcHudPanel::PersistLayout(bool bDetach) const
{
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr)
	{
		return;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	const FVector2D ParentSize = ParentGeometry.GetLocalSize();
	if (ParentSize.X <= 1.0f || ParentSize.Y <= 1.0f)
	{
		return;
	}
	const FVector2D PanelSize = HudLayoutRoot->GetCachedGeometry().GetLocalSize();
	if (PanelSize.X <= 1.0f || PanelSize.Y <= 1.0f)
	{
		return;
	}
	const FVector2D Position = ParentGeometry.AbsoluteToLocal(
		HudLayoutRoot->GetCachedGeometry().GetAbsolutePosition());
	const FVector2D Anchor = bHasSavedLayoutAnchor ? SavedLayoutAnchor : FVector2D(
		FMath::Clamp((Position.X + PanelSize.X * 0.5f) / ParentSize.X, 0.0f, 1.0f),
		FMath::Clamp((Position.Y + PanelSize.Y * 0.5f) / ParentSize.Y, 0.0f, 1.0f));
	// ADR 0046 P2: the character's layout profile, written by the store at most once a second,
	// through the window manager that presented the panel.
	UAcUiWindowManager* WindowManager = PresentingWindowManager.IsValid()
		? PresentingWindowManager.Get() : UAcUiWindowManager::Get(GetWorld());
	if (WindowManager == nullptr)
	{
		return;
	}
	// Its own size, never a shrink docking made for this session.
	const FVector2D Size = HudResizableRoot != nullptr ? ToProfileResizableSize(GetDockOwnSize(), ParentSize)
		: FVector2D::ZeroVector;
	WindowManager->RecordPanelPlacement(GetHudPanelId(), Anchor,
		Size.X > 0.0f && Size.Y > 0.0f ? &Size : nullptr, bDetach);
}
