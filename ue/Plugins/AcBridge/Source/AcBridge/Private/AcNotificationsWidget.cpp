#include "AcNotificationsWidget.h"

#include "AcTextStyle.h"
#include "AcUiHudZones.h"
#include "AcUiPresentation.h"
#include "AcUiSkin.h"
#include "AcUiThemeFonts.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/SizeBox.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Kit/AcUiSkinBorder.h"
#include "Styling/SlateBrush.h"

/** Retail's spew box is 450 wide on a 800-wide view; ours reads at arm's length on wider screens. */
static constexpr float NotificationsMaxWidth = 600.0f;
static constexpr int32 NotificationsTextSize = 15;
static constexpr float NotificationsOverPanelPadding = 12.0f;
/**
 * #8689: gvbz's ACUI standard (standards/08_menus_and_tooltips.md "Notices", standards/03_text.md)
 * sets frameless notices in bold 17 design px (12.75 pt at 96 DPI) on a 24-unit line (Quattrocento
 * Bold natural height at 17 px is 20 px -> 1.2x line height = 24 px).
 */
static constexpr float NotificationsAcuiTextPoints = 12.75f;
static constexpr float NotificationsAcuiLineHeight = 1.2f;

UAcNotificationsWidget::UAcNotificationsWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	HudPanelId = TEXT("Notifications");
	SetIsFocusable(false);
}

TSharedRef<SWidget> UAcNotificationsWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		UCanvasPanel* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
		WidgetTree->RootWidget = Canvas;

		Frame = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("NotificationsFrame"));
		Frame->SetMaxDesiredWidth(NotificationsMaxWidth);
		if (UCanvasPanelSlot* FrameSlot = Canvas->AddChildToCanvas(Frame))
		{
			// Top centre, at its zone (ADR 0046 P4). It takes no HUD layout, so nothing re-places it; its
			// slot is the same on every viewport (Mattekar.UI.HudZones.NotificationsFixed).
			AcUiHudZones::ApplySlot(*FrameSlot, GetHudPanelId(), AcUiHudZones::GReferenceViewport);
			FrameSlot->SetAutoSize(true);
		}

		Plate = WidgetTree->ConstructWidget<UAcUiSkinBorder>(UAcUiSkinBorder::StaticClass(), TEXT("NotificationsPlate"));
		Plate->SetPadding(FMargin(10.0f, 4.0f));
		Frame->AddChild(Plate);

		UVerticalBox* Stack = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("NotificationsLines"));
		Plate->SetContent(Stack);

		LineBlocks.Reset();
		LineSeverities.Init(EAcNotificationSeverity::Info, FAcNotificationStack::MaxLines);
		for (int32 Index = 0; Index < FAcNotificationStack::MaxLines; ++Index)
		{
			UTextBlock* Block = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass(),
				FName(*FString::Printf(TEXT("NotificationLine%d"), Index)));
			Block->SetJustification(ETextJustify::Center);
			// A fixed wrap width: auto-wrap follows the block's last allotted width, which in an
			// auto-sized, centred stack is the widest line so far (a short first line wraps later ones).
			Block->SetWrapTextAt(NotificationsMaxWidth - 20.0f);
			Block->SetShadowOffset(FVector2D(1.0f, 1.0f));
			Block->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
			Block->SetVisibility(ESlateVisibility::Collapsed);
			if (UVerticalBoxSlot* LineSlot = Stack->AddChildToVerticalBox(Block))
			{
				LineSlot->SetHorizontalAlignment(HAlign_Center);
			}
			LineBlocks.Add(Block);
		}
		PaintPlate();
	}
	return Super::RebuildWidget();
}

bool UAcNotificationsWidget::IsAcuiStyled()
{
	static const FName AcuiSkinName(TEXT("acui"));
	return AcUiSkin::GetActiveSkin() == AcuiSkinName;
}

void UAcNotificationsWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// The plate and typography follow live theme, Text Scale, and High Contrast toggles.
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	AcTextStyle::OnPresentationRefresh().AddWeakLambda(this, [this]() { PaintPlate(); });
	PaintPlate();
}

void UAcNotificationsWidget::NativeDestruct()
{
	AcTextStyle::OnPresentationRefresh().RemoveAll(this);
	Super::NativeDestruct();
}

void UAcNotificationsWidget::PaintPlate()
{
	if (Plate == nullptr)
	{
		return;
	}
	const bool bAcui = IsAcuiStyled();
	// Normal contrast: frameless text carried by shadow (plus 1 px dark outline under ACUI so bold
	// gold text stays crisp over bright ground). High Contrast: a dark plate behind the stack.
	// Over a window, panel or menu (#10470) they have the plate too: solid, so nothing reads through it, with a
	// tooltip's thin edge, and with the same room above and below the text, enough to cover a window's title at its
	// default place. The plate grows up and down around the text, which stays where it is.
	const bool bHighContrast = AcUiPresentation::IsHighContrast();
	const bool bPlate = bHighContrast || bOverPanel;
	const float PlainVertical = bAcui && !bHighContrast ? 0.0f : 4.0f;
	const float Vertical = bOverPanel ? NotificationsOverPanelPadding : PlainVertical;
	Plate->SetPadding(FMargin(bAcui && !bPlate ? 0.0f : 10.0f, Vertical));
	Frame->SetRenderTranslation(FVector2D(0.0, PlainVertical - Vertical));
	const FLinearColor Edge = AcTextStyle::Accent();
	FSlateBrush Brush;
	Brush.DrawAs = bOverPanel ? ESlateBrushDrawType::RoundedBox : ESlateBrushDrawType::Image;
	Brush.OutlineSettings = FSlateBrushOutlineSettings(FVector4(3.0f, 3.0f, 3.0f, 3.0f),
		FSlateColor(FLinearColor(Edge.R, Edge.G, Edge.B, 0.30f)), 1.0f);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Plate->SetBrush(Brush);
	Plate->SetThinBorder(bOverPanel);
	Plate->SetBrushColor(AcTextStyle::Color(AcTextStyle::EAcPaletteRole::PanelInset, bOverPanel ? 1.0f : bPlate ? 0.88f : 0.0f));

	FSlateFontInfo LineFont = bAcui
		? AcUiThemeFonts::MakeFont(AcUiThemeFonts::ESlot::Functional, NotificationsAcuiTextPoints,
			FName(TEXT("Bold")), 0)
		: AcTextStyle::Font(AcTextStyle::EAcTextRole::Body, AcTextStyle::EAcTextSurface::Hud, NotificationsTextSize);
	if (bAcui)
	{
		LineFont.OutlineSettings.OutlineSize = 1;
		LineFont.OutlineSettings.OutlineColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.85f);
		LineFont.OutlineSettings.bApplyOutlineToDropShadows = false;
	}
	const float LineHeight = bAcui ? NotificationsAcuiLineHeight : 1.0f;
	for (UTextBlock* Block : LineBlocks)
	{
		if (Block != nullptr)
		{
			Block->SetFont(LineFont);
			Block->SetLineHeightPercentage(LineHeight);
		}
	}
	PaintLineColors();
}

void UAcNotificationsWidget::PaintLineColors()
{
	const bool bAcui = IsAcuiStyled();
	// Mattekar and Classic draw every line in horn gold (F6b Q3); under ACUI, info uses gvbz's
	// ink text colour (color.text, #F9F9F3) and warnings use warning red (color.negative, #E26054).
	const FLinearColor InfoColor = AcTextStyle::Color(
		bAcui ? AcTextStyle::EAcPaletteRole::Text : AcTextStyle::EAcPaletteRole::Accent);
	const FLinearColor WarningColor = AcTextStyle::Color(
		bAcui ? AcTextStyle::EAcPaletteRole::Negative : AcTextStyle::EAcPaletteRole::Accent);
	for (int32 Index = 0; Index < LineBlocks.Num(); ++Index)
	{
		if (UTextBlock* Block = LineBlocks[Index])
		{
			const bool bWarning = LineSeverities.IsValidIndex(Index) &&
				LineSeverities[Index] == EAcNotificationSeverity::Warning;
			Block->SetColorAndOpacity(FSlateColor(bWarning ? WarningColor : InfoColor));
		}
	}
}

void UAcNotificationsWidget::ShowLines(const TArray<FAcNotificationLine>& Lines)
{
	if (LineSeverities.Num() != LineBlocks.Num())
	{
		LineSeverities.Init(EAcNotificationSeverity::Info, LineBlocks.Num());
	}
	for (int32 Index = 0; Index < LineBlocks.Num(); ++Index)
	{
		UTextBlock* Block = LineBlocks[Index];
		if (Block == nullptr)
		{
			continue;
		}
		if (Lines.IsValidIndex(Index))
		{
			LineSeverities[Index] = Lines[Index].Severity;
			Block->SetText(Lines[Index].Text);
			Block->SetRenderOpacity(FAcNotificationStack::Opacity(Lines[Index]));
			Block->SetVisibility(ESlateVisibility::HitTestInvisible);
		}
		else
		{
			LineSeverities[Index] = EAcNotificationSeverity::Info;
			Block->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
	PaintLineColors();
	SetVisibility(Lines.IsEmpty() ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
}

void UAcNotificationsWidget::GatherWindows(const TArray<UAcHudPanel*>& Stack, TArray<FBox2D>& OutWindows)
{
	OutWindows.Reset();
	for (const UAcHudPanel* Panel : Stack)
	{
		FBox2D Window(ForceInit);
		if (Panel && Panel->IsVisible() && Panel->GetFrameCanvasRect(Window))
		{
			OutWindows.Add(Window);
		}
	}
}

FBox2D UAcNotificationsWidget::ToLayoutUnits(const FSlateRect& Rect) const
{
	const FGeometry& Geometry = GetCachedGeometry();
	return FBox2D(FVector2D(Geometry.AbsoluteToLocal(Rect.GetTopLeft())),
		FVector2D(Geometry.AbsoluteToLocal(Rect.GetBottomRight())));
}

void UAcNotificationsWidget::PlateOver(const TArray<FBox2D>& Behind, const FVector2D& View)
{
	const UCanvasPanelSlot* FrameSlot = Frame ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
	bool bOver = false;
	if (FrameSlot && !Behind.IsEmpty() && GetVisibility() != ESlateVisibility::Collapsed)
	{
		// The lines as they are about to be laid out: the plate is there in their first frame.
		Frame->ForceLayoutPrepass();
		const FVector2D Size = FVector2D(Frame->GetDesiredSize());
		const FVector2D TopLeft = FrameSlot->GetAnchors().Minimum * View + FrameSlot->GetPosition() -
			FrameSlot->GetAlignment() * Size;
		const FBox2D Lines(TopLeft, TopLeft + Size);
		bOver = Behind.ContainsByPredicate([&Lines](const FBox2D& Rect) { return Lines.Intersect(Rect); });
	}
	if (bOverPanel != bOver)
	{
		bOverPanel = bOver;
		PaintPlate();
	}
}
