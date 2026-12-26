#include "AcHudPanel.h"

#include "AcEditHudDomain.h"
#include "AcEditHudNameBarPlacement.h"
#include "AcInventoryHelpers.h"
#include "AcLayoutProfileStore.h"
#include "AcShellGamepad.h"
#include "AcTextStyle.h"
#include "AcTooltipWidget.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiSkin.h"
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
	HudDragHandleBorder = HandleBorder;
	HandleBorder->SetPadding(FMargin(GAcEditHudNameBarPaddingX, 0.0f));
	HandleBorder->SetHorizontalAlignment(HAlign_Center);
	HandleBorder->SetVerticalAlignment(VAlign_Center);
	HudDragHandleText = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(), TEXT("HudDragHandleText"));
	HudDragHandleText->SetText(AcUiPanels::GetDisplayName(GetHudPanelId()));
	HudDragHandleText->SetJustification(ETextJustify::Center);
	AcTextStyle::RegisterText(HudDragHandleText, AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud);
	HudDragHandleText->SetVisibility(ESlateVisibility::HitTestInvisible);
	SyncEditHudChromeLook();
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
	// #8689: under a skin with gem signs (ACUI), show its dark settings sign over the gem rather than the
	// token slider marks so the settings control reads distinctly from edit_hud_handle beside it.
	HudElementSettingsButton->SetSkinSign(TEXT("sym_settings_xs"));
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
	const auto ApplyTooltip = [HandleBox]()
	{
		UAcTooltipWidget::Apply(HandleBox, AcShellGamepad::ForDevice(NSLOCTEXT("MattekarEditHud", "ResizeGrip", "Drag to resize"),
			NSLOCTEXT("MattekarEditHud", "ResizeGripPad", "Hold A and move to resize")));
	};
	ApplyTooltip();
	AcShellGamepad::FollowDevice(*HandleBox, ApplyTooltip);
	HudResizeGripPlate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("HudResizeGripPlate"));
	HudResizeGripPlate->SetPadding(FMargin(0.0f));
	HudResizeGripPlate->SetBrushColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f));
	UCanvasPanel* GripCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("HudResizeGripCanvas"));
	HudResizeGripCanvas = GripCanvas;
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
	SyncEditHudChromeLook();
	return Size;
}

void UAcHudPanel::SyncEditHudChromeLook()
{
	const bool bSkinHandle = AcUiSkin::Find(TEXT("edit_hud_handle")) != nullptr;
	if (HudDragHandleBorder != nullptr)
	{
		const FLinearColor Wanted = bSkinHandle
			? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Panel, 0.94f)
			: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f);
		if (!HudDragHandleBorder->GetBrushColor().Equals(Wanted))
		{
			HudDragHandleBorder->SetBrushColor(Wanted);
		}
	}
	if (HudDragHandleText != nullptr)
	{
		const FLinearColor Wanted = bSkinHandle
			? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent)
			: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelInset);
		HudDragHandleText->SetColorAndOpacity(FSlateColor(Wanted));
	}
	if (HudResizeGripPlate != nullptr)
	{
		const bool bSkinResize = AcUiSkin::Find(TEXT("edit_hud_resize")) != nullptr;
		if (bSkinResize)
		{
			if (!HudResizeGripPlate->GetBrushColor().Equals(FLinearColor::Transparent))
			{
				HudResizeGripPlate->SetBrushColor(FLinearColor::Transparent);
			}
			if (HudResizeGripCanvas != nullptr && HudResizeGripCanvas->GetVisibility() != ESlateVisibility::Collapsed)
			{
				HudResizeGripCanvas->SetVisibility(ESlateVisibility::Collapsed);
			}
		}
		else
		{
			// Hover (and a resize in progress): the brighter horn, as a kit control lifts under the pointer.
			const USizeBox* HandleBox = Cast<USizeBox>(HudResizeHandle.Get());
			const bool bHot = bResizingLayout || (HandleBox != nullptr && HandleBox->IsHovered());
			const FLinearColor Wanted = bHot ? AcTextStyle::Color(AcTextStyle::EAcPaletteRole::AccentStrong)
				: AcTextStyle::Color(AcTextStyle::EAcPaletteRole::Accent, 0.95f);
			if (!HudResizeGripPlate->GetBrushColor().Equals(Wanted))
			{
				HudResizeGripPlate->SetBrushColor(Wanted);
			}
			if (HudResizeGripCanvas != nullptr && HudResizeGripCanvas->GetVisibility() != ESlateVisibility::HitTestInvisible)
			{
				HudResizeGripCanvas->SetVisibility(ESlateVisibility::HitTestInvisible);
			}
		}
	}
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
		// No higher than the canvas's top (over the frame's top edge when there is less room). The
		// padding is in the frame's own units, which its element scale (ADR 0046 P5-3) enlarges on the canvas.
		const float Scale = FMath::Max(0.01f, static_cast<float>(AppliedElementScale));
		const float Above = GAcEditHudNameBarMinHeight + GAcEditHudNameBarGap;
		const float Outside = -FMath::Min(Above, FMath::Max(0.0f, static_cast<float>(Frame.Min.Y)) / Scale);
		AcSetOverlaySlot(*SettingsSlot, HAlign_Right, VAlign_Top, FMargin(-Above, Outside, 0.0f, 0.0f));
	}
}

void UAcHudPanel::SyncEditHudNameBar(const FVector2D& CanvasSize)
{
	EditHudRowCanvasRect = FBox2D(ForceInit);
	EditHudGripCanvasRect = FBox2D(ForceInit);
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
	const float Height = FMath::Max(GAcEditHudNameBarMinHeight, FMath::CeilToFloat(TextSize.Y + GAcEditHudNameBarPaddingY * 2.0f));
	const bool bSkinHandle = AcUiSkin::Find(TEXT("edit_hud_handle")) != nullptr;
	// #8689: under ACUI Quattrocento with positive letter spacing, measure against the live desired text width as
	// well so labels like "Item shortcuts" keep breathing room inside the name bar and never overflow the right edge.
	const double MeasuredWidth = bSkinHandle
		? FMath::Max(TextSize.X, static_cast<double>(HudDragHandleText->GetDesiredSize().X)) + 4.0
		: TextSize.X;
	const float HandleReserve = bSkinHandle ? Height : 0.0f;
	const float LeftPad = bSkinHandle ? HandleReserve + 6.0f : GAcEditHudNameBarPaddingX;
	const float RightPad = GAcEditHudNameBarPaddingX;
	const float Width = FMath::Max(GAcEditHudNameBarMinWidth,
		FMath::CeilToFloat(LeftPad + static_cast<float>(MeasuredWidth) + RightPad));
	if (HudDragHandleBorder != nullptr)
	{
		const FMargin WantedPadding(LeftPad, 0.0f, RightPad, 0.0f);
		if (HudDragHandleBorder->GetPadding() != WantedPadding)
		{
			HudDragHandleBorder->SetPadding(WantedPadding);
		}
	}
	SyncEditHudChromeLook();
	if (!FMath::IsNearlyEqual(HandleBox->GetWidthOverride(), Width) || !FMath::IsNearlyEqual(HandleBox->GetHeightOverride(), Height))
	{
		HandleBox->SetWidthOverride(Width);
		HandleBox->SetHeightOverride(Height);
	}
	if (HudElementSettingsBox && !FMath::IsNearlyEqual(HudElementSettingsBox->GetHeightOverride(), Height))
	{
		HudElementSettingsBox->SetHeightOverride(Height);
	}
	// #2584: the resize grip, at least as tall as the bar; a top-right one (the bars) joins the name bar's row.
	const bool bGripShown = HudResizeHandle && HudResizeHandle->GetVisibility() == ESlateVisibility::Visible;
	const float GripSize = bGripShown ? SyncHudResizeGripSize(Height) : 0.0f;
	const bool bTopGrip = bGripShown && GetResizeCorner() == EAcHudResizeCorner::TopRight;
	UOverlaySlot* GripSlot = bGripShown ? Cast<UOverlaySlot>(HudResizeHandle->Slot) : nullptr;
	if (GripSlot && !bTopGrip)
	{
		// Chat's grip keeps its place: inside the frame's bottom-right corner.
		AcSetOverlaySlot(*GripSlot, HAlign_Right, VAlign_Bottom, FMargin(0.0f));
	}
	FBox2D Frame(ForceInit);
	if (!GetFrameCanvasRect(Frame) || CanvasSize.X <= 1.0 || CanvasSize.Y <= 1.0)
	{
		return;
	}
	// #8721: the row, left to right: the name bar, the settings button, a top-right grip, in the frame's own units (its
	// rect is on the canvas, scaled by the element's Size %, ADR 0046 P5-3). It goes where it covers no other element and
	// no earlier element's row (UAcUiWindowManager::GatherEditHudChromeObstacles): above the frame where there is room,
	// else beside it, below it, or over its own top edge (AcEditHudNameBarPlacement::Place).
	const float SettingsButton = bSettings && HudElementSettingsBox
		? FMath::Max(Height, static_cast<float>(HudElementSettingsBox->GetDesiredSize().X)) : 0.0f;
	const float NameRowWidth = Width + (SettingsButton > 0.0f ? GAcEditHudSettingsGap + SettingsButton : 0.0f);
	const float GripLeftInRow = NameRowWidth + GAcEditHudSettingsGap;
	const float RowWidth = bTopGrip ? GripLeftInRow + GripSize : NameRowWidth;
	const float RowHeight = bTopGrip ? FMath::Max(Height, GripSize) : Height;
	const float Scale = FMath::Max(0.01f, static_cast<float>(AppliedElementScale));
	const UAcUiWindowManager* WindowManager = PresentingWindowManager.Get();
	TArray<FBox2D> Obstacles;
	if (WindowManager)
	{
		WindowManager->GatherEditHudChromeObstacles(*this, Obstacles);
	}
	const FAcEditHudNameBarPlacement Placement = AcEditHudNameBarPlacement::Place(Frame,
		FVector2D(RowWidth, RowHeight) * Scale, GAcEditHudNameBarGap * Scale, CanvasSize, Obstacles);
	const FVector2D RowTopLeft = (Placement.Rect.Min - Frame.Min) / Scale;
	// The pieces share the row's bottom (the grip may be taller than the bar).
	const float BarTop = static_cast<float>(RowTopLeft.Y) + RowHeight - Height;
	float GripLeft = static_cast<float>(RowTopLeft.X) + GripLeftInRow;
	float GripTop = static_cast<float>(RowTopLeft.Y) + RowHeight - GripSize;
	FBox2D RowRect = Placement.Rect;
	if (bTopGrip && Placement.Side == EAcEditHudNameBarSide::Above && !Placement.bFromRight)
	{
		// Above a frame wider than the row, the grip sits at the frame's top-right corner, the corner it resizes from
		// (the experience bar's width grip at its right end), where that is clear too.
		const float FrameWidth = static_cast<float>(Frame.GetSize().X) / Scale;
		const float CornerLeft = FrameWidth - GripSize;
		const FBox2D Corner(Frame.Min + FVector2D(CornerLeft, GripTop) * Scale,
			Frame.Min + FVector2D(CornerLeft + GripSize, GripTop + GripSize) * Scale);
		if (CornerLeft > static_cast<float>(RowTopLeft.X) + GripLeftInRow && Corner.Max.X <= CanvasSize.X &&
			AcEditHudNameBarPlacement::IsClear(Corner, Obstacles))
		{
			GripLeft = CornerLeft;
			RowRect.Max.X = RowRect.Min.X + NameRowWidth * Scale;
			EditHudGripCanvasRect = Corner;
		}
	}
	EditHudRowCanvasRect = RowRect;
	// Each piece at its place in the frame's overlay; the far sides' negative padding keeps it out of the frame's
	// desired size (and lets it run past a frame narrower than the row, the link status dot).
	const auto PlacePiece = [](UWidget& Piece, float Left, float Top, float PieceWidth, float PieceHeight)
	{
		if (UOverlaySlot* PieceSlot = Cast<UOverlaySlot>(Piece.Slot))
		{
			AcSetOverlaySlot(*PieceSlot, HAlign_Left, VAlign_Top,
				FMargin(Left, Top, -(Left + PieceWidth), -(Top + PieceHeight)));
		}
	};
	PlacePiece(*HandleBox, static_cast<float>(RowTopLeft.X), BarTop, Width, Height);
	if (HudElementSettingsBox)
	{
		PlacePiece(*HudElementSettingsBox, static_cast<float>(RowTopLeft.X) + Width + GAcEditHudSettingsGap, BarTop,
			FMath::Max(SettingsButton, Height), Height);
	}
	if (GripSlot && bTopGrip)
	{
		PlacePiece(*HudResizeHandle, GripLeft, GripTop, GripSize, GripSize);
	}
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
		bHasPlayerResizableSize = Entry != nullptr && Entry->bHasSize;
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
		bHasPlayerResizableSize = Entry->bHasSize;
		if (!bHasPlayerResizableSize)
		{
			LastContentFittedHeight = 0.0f;
			RequestLayoutSettle();
		}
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
	const FVector2D Minimum = GetEffectiveResizeMinimumSize().ComponentMax(FVector2D(1.0, 1.0));
	const FVector2D Size = SnapResizeSize(ProfileLayoutSize.ComponentMax(Minimum),
		FVector2D(TNumericLimits<double>::Max()));
	HudResizableRoot->SetWidthOverride(Size.X);
	HudResizableRoot->SetHeightOverride(Size.Y);
}

/**
 * The canvas a panel's frame is placed on fills the panel, so it is as large as the panel is in this paint
 * (CanvasSize), and with no paint under way as it was in the last one. Its own geometry is always the last paint's: a
 * window closed while the resolution or the UI Scale changed opened for a frame where the old one put it.
 */
static FVector2D FindCanvasSize(const UWidget& Frame, const FVector2D& CanvasSize)
{
	return (CanvasSize.X > 1.0 && CanvasSize.Y > 1.0) || !Frame.GetParent() ? CanvasSize
		: FVector2D(Frame.GetParent()->GetCachedGeometry().GetLocalSize());
}

bool UAcHudPanel::ApplyContentFittedHeight(float DesiredHeight)
{
	if (HudResizableRoot == nullptr || bDraggingLayout || bResizingLayout || bHasPlayerResizableSize)
	{
		return false;
	}
	const float CurrentOwnHeight = bDockPlaced && DockOwnSize.Y > 1.0
		? static_cast<float>(DockOwnSize.Y) : HudResizableRoot->GetHeightOverride();
	const float ExpectedOwnHeight = LastContentFittedHeight > 0.0f
		? LastContentFittedHeight : static_cast<float>(DefaultResizableSize.Y);
	if (ExpectedOwnHeight > 0.0f && !FMath::IsNearlyEqual(CurrentOwnHeight, ExpectedOwnHeight, 0.5f))
	{
		// An explicit override (such as a test sizing the frame directly) owns the height.
		return false;
	}
	const float MinHeight = static_cast<float>(FMath::Max(1.0, GetEffectiveResizeMinimumSize().Y));
	const float TargetHeight = FMath::Max(MinHeight, DesiredHeight);
	if (FMath::IsNearlyEqual(CurrentOwnHeight, TargetHeight, 0.5f))
	{
		LastContentFittedHeight = CurrentOwnHeight;
		return false;
	}
	LastContentFittedHeight = TargetHeight;
	if (bDockPlaced)
	{
		DockOwnSize.Y = TargetHeight;
		return false;
	}
	const float OldHeight = HudResizableRoot->GetHeightOverride();
	HudResizableRoot->SetHeightOverride(TargetHeight);
	if (bHasSavedLayoutAnchor && OldHeight > 1.0f && HudLayoutRoot != nullptr && HudLayoutRoot->GetParent() != nullptr)
	{
		const FVector2D ParentSize = FindCanvasSize(*HudLayoutRoot, ElementCanvasSize);
		if (ParentSize.Y > 1.0)
		{
			// Keep the title bar's top edge pinned while the window grows or shrinks to its content, and keep it on the
			// canvas at its new height.
			RemeasureFrame();
			const double DeltaY = static_cast<double>(TargetHeight - OldHeight);
			SavedLayoutAnchor.Y = FMath::Clamp(SavedLayoutAnchor.Y + (DeltaY * 0.5) / ParentSize.Y, 0.0, 1.0);
			ApplyViewportRelativeLayout(ParentSize);
		}
	}
	return true;
}

bool UAcHudPanel::ClampPlayerHeightToEffectiveMinimum()
{
	return ClampPlayerHeightToMinimum(static_cast<float>(GetEffectiveResizeMinimumSize().Y));
}

bool UAcHudPanel::ClampPlayerHeightToMinimum(float InMinHeight)
{
	if (HudResizableRoot == nullptr || bDraggingLayout || bResizingLayout || !bHasPlayerResizableSize)
	{
		return false;
	}
	const float MinHeight = FMath::Max(1.0f, InMinHeight);
	const float CurrentOwnHeight = bDockPlaced && DockOwnSize.Y > 1.0
		? static_cast<float>(DockOwnSize.Y) : HudResizableRoot->GetHeightOverride();
	if (CurrentOwnHeight + 0.5f >= MinHeight)
	{
		return false;
	}
	if (bDockPlaced)
	{
		DockOwnSize.Y = MinHeight;
		return false;
	}
	const float OldHeight = HudResizableRoot->GetHeightOverride();
	HudResizableRoot->SetHeightOverride(MinHeight);
	if (bHasSavedLayoutAnchor && OldHeight > 1.0f && HudLayoutRoot != nullptr && HudLayoutRoot->GetParent() != nullptr)
	{
		const FVector2D ParentSize = FindCanvasSize(*HudLayoutRoot, ElementCanvasSize);
		if (ParentSize.Y > 1.0)
		{
			RemeasureFrame();
			const double DeltaY = static_cast<double>(MinHeight - OldHeight);
			SavedLayoutAnchor.Y = FMath::Clamp(SavedLayoutAnchor.Y + (DeltaY * 0.5) / ParentSize.Y, 0.0, 1.0);
			ApplyViewportRelativeLayout(ParentSize);
		}
	}
	return true;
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

void UAcHudPanel::SetElementOptionForSession(const FString& Key, const FString& Value)
{
	const FString* Current = ElementOptionValues.Find(Key);
	if (Value.IsEmpty() ? !Current : (Current && Current->Equals(Value, ESearchCase::IgnoreCase)))
	{
		return;
	}
	if (Value.IsEmpty())
	{
		ElementOptionValues.Remove(Key);
	}
	else
	{
		ElementOptionValues.Add(Key, Value);
	}
	OnElementOptionsChanged();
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
	const FVector2D ParentSize = FindCanvasSize(*HudLayoutRoot, CanvasSize);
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
	const FVector2D ParentSize = FindCanvasSize(*HudLayoutRoot, CanvasSize);
	if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0)
	{
		return;
	}
	// By id, so a mod's skin (a subclass with its own tree) takes its zone too; for the HUD's options (#2402).
	if (AcUiHudZones::ApplySlot(*CanvasSlot, GetHudPanelId(), ParentSize, GetHudZoneOptions()) ||
		!AcUiPanels::IsWindowZone(AcUiPanels::FindPlacementZone(GetHudPanelId(), GetWindowFrame() != nullptr)) ||
		!bCapturedDefaultLayout || DefaultAnchors.Minimum != DefaultAnchors.Maximum)
	{
		return;
	}
	// #8785: a window at its authored slot (a contextual window docking does not place: its host closed, Original
	// View, or no room beside it) is kept on the canvas, as ComputeUndockedRect and the layout check model it. A slot
	// authored for a wide screen (Housing's at 58% across, 500 wide) otherwise hangs off a 1024x768 one at UI Scale 1.5.
	FVector2D Size = FVector2D(HudLayoutRoot->GetDesiredSize());
	if ((Size.X <= 1.0 || Size.Y <= 1.0) && HudLayoutRoot->GetVisibility() != ESlateVisibility::Collapsed)
	{
		HudLayoutRoot->ForceLayoutPrepass();
		Size = FVector2D(HudLayoutRoot->GetDesiredSize());
	}
	if (Size.X <= 1.0 || Size.Y <= 1.0)
	{
		return;
	}
	const FBox2D Authored = ComputeAuthoredSlotRect(ParentSize, Size);
	const FVector2D Position = FVector2D(DefaultOffsets.Left, DefaultOffsets.Top) +
		AcUiKeepOnViewportShift(Authored, ParentSize);
	if (!CanvasSlot->GetPosition().Equals(Position, 0.001))
	{
		CanvasSlot->SetPosition(Position);
	}
}

FBox2D UAcHudPanel::ComputeAuthoredSlotRect(const FVector2D& CanvasSize, const FVector2D& Size) const
{
	// A point anchor: the slot's position from it, less its alignment's share of the frame.
	const FVector2D TopLeft = FVector2D(DefaultAnchors.Minimum) * CanvasSize +
		FVector2D(DefaultOffsets.Left, DefaultOffsets.Top) - DefaultAlignment * Size;
	return FBox2D(TopLeft, TopLeft + Size);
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
	// #2535: a window's first open is its canvas's first paint. A frame never laid out is measured now: the saved
	// place applies on that first paint, not a frame later (a window first painted at its authored slot).
	const FVector2D ParentSize = FindCanvasSize(*HudLayoutRoot, CanvasSize);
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
	bHasPlayerResizableSize = false;
	LastContentFittedHeight = 0.0f;
	DefaultPlacementCascade = INDEX_NONE;
	bDockPlaced = false;
	PlacementOrigin = EAcHudPlacementOrigin::Authored;
	RequestLayoutSettle();
}

bool UAcHudPanel::AbsoluteToFrameCanvas(const FBox2D& AbsoluteRect, FBox2D& OutCanvasRect) const
{
	OutCanvasRect = FBox2D(ForceInit);
	if (HudLayoutRoot == nullptr || HudLayoutRoot->GetParent() == nullptr || !AbsoluteRect.bIsValid)
	{
		return false;
	}
	const FGeometry& ParentGeometry = HudLayoutRoot->GetParent()->GetCachedGeometry();
	if (ParentGeometry.GetLocalSize().X <= 1.0f)
	{
		return false;
	}
	OutCanvasRect = FBox2D(FVector2D(ParentGeometry.AbsoluteToLocal(FVector2f(AbsoluteRect.Min))),
		FVector2D(ParentGeometry.AbsoluteToLocal(FVector2f(AbsoluteRect.Max))));
	return true;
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
		// The authored slot: a point anchor, the slot's position from it, and its alignment; kept on the canvas
		// (#8764: at 1024x768 at UI Scale 1.5 a slot authored for a wide screen hung off its right edge).
		const FBox2D Authored = ComputeAuthoredSlotRect(CanvasSize, Size);
		TopLeft = Authored.Min + AcUiKeepOnViewportShift(Authored, CanvasSize);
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
