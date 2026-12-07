#include "AcRetailUiHostWidget.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AcChatRetailSurface.h"
#include "AcInventoryRetailSurface.h"
#include "AcOriginalViewPaperDoll.h"
#include "AcOriginalViewRetailArt.h"
#include "AcRadarRetailSurface.h"
#include "AcRetailBarberSurface.h"
#include "AcRetailDialogSurface.h"
#include "AcRetailWindowControls.h"
#include "AcRetailWindowSurface.h"
#endif
#include "AcRetailTooltipDisplay.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Rendering/DrawElements.h"

void UAcRetailUiHostWidget::SetCleanFeed(bool bEnabled)
{
	const ESlateVisibility DesiredVisibility = bEnabled ? ESlateVisibility::Collapsed : ESlateVisibility::SelfHitTestInvisible;
	if (GetVisibility() != DesiredVisibility)
	{
		SetVisibility(DesiredVisibility);
	}
}

TSharedRef<SWidget> UAcRetailUiHostWidget::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailUiCanvas"));
		WidgetTree->RootWidget = Canvas;
		ScreenNotices = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailScreenNotices"));
		ScreenNotices->SetVisibility(ESlateVisibility::Collapsed);
		UCanvasPanelSlot* NoticeSlot = Canvas->AddChildToCanvas(ScreenNotices);
		NoticeSlot->SetAnchors(FAnchors(0.5f, 0.0f));
		NoticeSlot->SetAlignment(FVector2D(0.5, 0.0));
		NoticeSlot->SetZOrder(-1);
	}
	return Super::RebuildWidget();
}

#if WITH_DEV_AUTOMATION_TESTS
static void InspectHostedPaint(const UWidget& Widget, TArray<FString>& OutSources)
{
	if (!Widget.IsVisible() || Widget.GetRenderOpacity() <= 0.0f)
	{
		return;
	}
	const UClass* Type = Widget.GetClass();
	if (Type == UCanvasPanel::StaticClass() || Type == UOverlay::StaticClass())
	{
		for (const UWidget* Child : static_cast<const UPanelWidget&>(Widget).GetAllChildren())
		{
			if (Child)
			{
				InspectHostedPaint(*Child, OutSources);
			}
		}
		return;
	}
	if (Type == UImage::StaticClass())
	{
		const FSlateBrush& Brush = static_cast<const UImage&>(Widget).GetBrush();
		if (Brush.DrawAs == ESlateBrushDrawType::NoDrawType || AcIsRetailWindowTexture(Brush.GetResourceObject()))
		{
			return;
		}
	}
	if (Type == UAcInventoryRetailSurface::StaticClass())
	{
		AcOriginalView::AppendUnexpectedPaperDollAssets(
			static_cast<const UAcInventoryRetailSurface&>(Widget).GetDollFigureForAudit(),
			TEXT("Inventory figure"), OutSources);
		return;
	}
	if (Type == UAcRetailWindowSurface::StaticClass())
	{
		AcOriginalView::AppendUnexpectedPaperDollAssets(
			static_cast<const UAcRetailWindowSurface&>(Widget).GetViewportFigureForAudit(),
			TEXT("Hosted window portrait"), OutSources);
		return;
	}
	if (Type == UAcChatRetailSurface::StaticClass() || Type == UAcRadarRetailSurface::StaticClass() ||
		Type == UAcRetailDialogSurface::StaticClass() || Type == UAcRetailBarberSurface::StaticClass() ||
		Type == UAcRetailWindowControls::StaticClass())
	{
		// These concrete surfaces paint the installed window canvas or transparent input handles.
		return;
	}
	OutSources.AddUnique(FString::Printf(TEXT("Retail UI host: %s (%s)"), *Widget.GetName(), *Type->GetName()));
}

void UAcRetailUiHostWidget::AppendUnexpectedPaint(TArray<FString>& OutSources) const
{
	if (Canvas)
	{
		InspectHostedPaint(*Canvas, OutSources);
	}
	if (DragIcon)
	{
		if (!AcIsRetailWindowTexture(DragBrush.GetResourceObject()))
		{
			OutSources.AddUnique(TEXT("Retail UI host: unknown drag texture"));
		}
	}
	if (TooltipPointer && !AcIsRetailWindowTexture(TooltipBrush.GetResourceObject()))
	{
		OutSources.AddUnique(TEXT("Retail UI host: unknown tooltip texture"));
	}
}
#endif

/**
 * The frame a hosted window sits in (with any shell under it and controls over it): its parent, when that parent stands
 * on the canvas.
 */
static UOverlay* FindFrame(const UWidget& Window, const UCanvasPanel* Canvas)
{
	UOverlay* Frame = Cast<UOverlay>(Window.GetParent());
	return Canvas && Frame && Frame->GetParent() == Canvas ? Frame : nullptr;
}

void UAcRetailUiHostWidget::Place(UWidget& Window, const FIntPoint& Pixel, bool bShown, int32 ZOrder)
{
	if (!Canvas)
	{
		TakeWidget();
	}
	if (!Canvas)
	{
		return;
	}
	UOverlay* Frame = FindFrame(Window, Canvas);
	if (!Frame)
	{
		Frame = WidgetTree->ConstructWidget<UOverlay>(UOverlay::StaticClass());
		Frame->AddChild(&Window);
		Canvas->AddChildToCanvas(Frame);
	}
	UCanvasPanelSlot* FrameSlot = Cast<UCanvasPanelSlot>(Frame->Slot);
	if (!FrameSlot)
	{
		return;
	}
	FrameSlot->SetAutoSize(true);
	if (FrameSlot->GetZOrder() != ZOrder)
	{
		FrameSlot->SetZOrder(ZOrder);
	}
	// Retail places windows in screen pixels; the canvas counts in the viewport's UI units.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const FVector2D Position = FVector2D(Pixel) / (Scale > 0.0f ? Scale : 1.0f);
	if (!FrameSlot->GetPosition().Equals(Position, 0.01))
	{
		FrameSlot->SetPosition(Position);
	}
	const ESlateVisibility FrameVisibility = bShown ? ESlateVisibility::SelfHitTestInvisible : ESlateVisibility::Collapsed;
	if (Frame->GetVisibility() != FrameVisibility)
	{
		Frame->SetVisibility(FrameVisibility);
	}
}

bool UAcRetailUiHostWidget::SetControls(UWidget& Window, UWidget& Controls)
{
	UOverlay* Frame = FindFrame(Window, Canvas);
	if (!Frame)
	{
		return false;
	}
	if (Controls.GetParent() != Frame)
	{
		// Over the window and as large as it: the frame's size stays the window's.
		if (UOverlaySlot* ControlsSlot = Frame->AddChildToOverlay(&Controls))
		{
			ControlsSlot->SetHorizontalAlignment(HAlign_Fill);
			ControlsSlot->SetVerticalAlignment(VAlign_Fill);
		}
	}
	return true;
}

bool UAcRetailUiHostWidget::SetShell(UWidget& Window, UWidget& Shell, const FIntPoint& Offset)
{
	UOverlay* Frame = FindFrame(Window, Canvas);
	if (!Frame)
	{
		return false;
	}
	if (Shell.GetParent() != Frame)
	{
		// Under the window: the overlay draws its children in the order they were added (an insert would still be
		// drawn last), so the frame is built again with the shell first and the rest over it as they stood.
		TArray<UWidget*> Over = Frame->GetAllChildren();
		Frame->ClearChildren();
		if (UOverlaySlot* ShellSlot = Frame->AddChildToOverlay(&Shell))
		{
			ShellSlot->SetHorizontalAlignment(HAlign_Left);
			ShellSlot->SetVerticalAlignment(VAlign_Top);
		}
		for (UWidget* Child : Over)
		{
			UOverlaySlot* ChildSlot = Child ? Frame->AddChildToOverlay(Child) : nullptr;
			if (ChildSlot && Child != &Window)
			{
				// The window's controls, as SetControls lays them.
				ChildSlot->SetHorizontalAlignment(HAlign_Fill);
				ChildSlot->SetVerticalAlignment(VAlign_Fill);
			}
		}
	}
	if (UOverlaySlot* WindowSlot = Cast<UOverlaySlot>(Window.Slot))
	{
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
		const FVector2D Units = FVector2D(Offset) / (Scale > 0.0f ? Scale : 1.0f);
		const FMargin Offsetting(static_cast<float>(Units.X), static_cast<float>(Units.Y), 0.0f, 0.0f);
		if (!(WindowSlot->GetPadding() == Offsetting))
		{
			WindowSlot->SetPadding(Offsetting);
		}
	}
	return true;
}

void UAcRetailUiHostWidget::Remove(UWidget& Window)
{
	if (UOverlay* Frame = FindFrame(Window, Canvas))
	{
		Frame->ClearChildren();
		Frame->RemoveFromParent();
	}
}

FReply UAcRetailUiHostWidget::PassPointerDown(const UWidget& From, const FPointerEvent& Event)
{
	UOverlay* FromFrame = FindFrame(From, Canvas);
	if (!FromFrame)
	{
		return FReply::Unhandled();
	}
	// What stands under From, top first: what lies under it in its own frame, then the frames beneath its own.
	TArray<UWidget*> Beneath;
	for (int32 Index = FromFrame->GetChildIndex(&From) - 1; Index >= 0; --Index)
	{
		Beneath.Add(FromFrame->GetChildAt(Index));
	}
	// The canvas draws a higher ZOrder over a lower, and a later child over an earlier one at the same ZOrder.
	struct FStanding
	{
		UOverlay* Frame = nullptr;
		int32 ZOrder = 0;
		int32 Index = 0;
	};
	TArray<FStanding> Frames;
	for (int32 Index = 0; Index < Canvas->GetChildrenCount(); ++Index)
	{
		UOverlay* Frame = Cast<UOverlay>(Canvas->GetChildAt(Index));
		const UCanvasPanelSlot* FrameSlot = Frame ? Cast<UCanvasPanelSlot>(Frame->Slot) : nullptr;
		if (FrameSlot && (Frame == FromFrame || Frame->IsVisible()))
		{
			Frames.Add({Frame, FrameSlot->GetZOrder(), Index});
		}
	}
	Frames.Sort([](const FStanding& Lower, const FStanding& Upper)
	{
		return Lower.ZOrder != Upper.ZOrder ? Lower.ZOrder < Upper.ZOrder : Lower.Index < Upper.Index;
	});
	const int32 FromPlace = Frames.IndexOfByPredicate([FromFrame](const FStanding& Standing)
	{
		return Standing.Frame == FromFrame;
	});
	for (int32 Place = FromPlace - 1; Place >= 0; --Place)
	{
		for (int32 Index = Frames[Place].Frame->GetChildrenCount() - 1; Index >= 0; --Index)
		{
			Beneath.Add(Frames[Place].Frame->GetChildAt(Index));
		}
	}
	// Each widget there that takes the pointer is offered the press in turn, until one takes it.
	const FVector2D Screen = Event.GetScreenSpacePosition();
	for (UWidget* Candidate : Beneath)
	{
		if (!Candidate || Candidate->GetVisibility() != ESlateVisibility::Visible)
		{
			continue;
		}
		// The pointer's position is in desktop space, as the geometry Slate last laid the widget out at (not its
		// window-relative paint geometry).
		const FGeometry Geometry = Candidate->GetTickSpaceGeometry();
		if (!Geometry.IsUnderLocation(Screen))
		{
			continue;
		}
		if (FReply Reply = Candidate->TakeWidget()->OnMouseButtonDown(Geometry, Event); Reply.IsEventHandled())
		{
			if (const TSharedPtr<SWidget> DragSource = Reply.GetDetectDragRequest())
			{
				// The covering window's pointer path does not contain the forwarded drag source.
				FSlateApplication& Slate = FSlateApplication::Get();
				FWidgetPath DragSourcePath;
				if (Slate.GeneratePathToWidgetUnchecked(DragSource.ToSharedRef(), DragSourcePath))
				{
					Slate.ProcessReply(DragSourcePath, Reply, &DragSourcePath, &Event, Event.GetUserIndex());
				}
				return FReply::Handled();
			}
			return Reply;
		}
	}
	return FReply::Unhandled();
}

bool UAcRetailUiHostWidget::Holds(const UWidget& Window) const
{
	return FindFrame(Window, Canvas) != nullptr;
}

bool UAcRetailUiHostWidget::Contains(const UWidget& Widget) const
{
	for (const UWidget* Walk = &Widget; Walk; Walk = Walk->GetParent())
	{
		if (Canvas && Walk == Canvas)
		{
			return true;
		}
	}
	return false;
}

void UAcRetailUiHostWidget::SetScreenNotices(const FSlateBrush* Brush)
{
	if (!ScreenNotices)
	{
		return;
	}
	if (!Brush)
	{
		if (ScreenNotices->GetVisibility() != ESlateVisibility::Collapsed)
		{
			ScreenNotices->SetVisibility(ESlateVisibility::Collapsed);
			ScreenNotices->SetBrush(FSlateBrush());
		}
		return;
	}
	const FSlateBrush& Current = ScreenNotices->GetBrush();
	if (Current.GetResourceObject() != Brush->GetResourceObject() || Current.ImageSize != Brush->ImageSize)
	{
		ScreenNotices->SetBrush(*Brush);
	}
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const double Units = Scale > 0.0f ? 1.0 / Scale : 1.0;
	UCanvasPanelSlot* NoticeSlot = CastChecked<UCanvasPanelSlot>(ScreenNotices->Slot);
	const FVector2D Position(0.0, 20.0 * Units);
	const FVector2D Size = Brush->ImageSize * Units;
	if (!NoticeSlot->GetPosition().Equals(Position, 0.01) || !NoticeSlot->GetSize().Equals(Size, 0.01))
	{
		NoticeSlot->SetPosition(Position);
		NoticeSlot->SetSize(Size);
	}
	ScreenNotices->SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UAcRetailUiHostWidget::SetDragIcon(UTexture2D* Icon, const FVector2D& PointerScreen)
{
	if (DragIcon != Icon)
	{
		DragIcon = Icon;
		DragBrush.SetResourceObject(Icon);
		DragBrush.DrawAs = ESlateBrushDrawType::Image;
		if (Icon)
		{
			DragBrush.ImageSize = FVector2D(Icon->GetSizeX(), Icon->GetSizeY());
		}
	}
	DragPointer = PointerScreen;
	if (const TSharedPtr<SWidget> Slate = GetCachedWidget())
	{
		Slate->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

void UAcRetailUiHostWidget::SetTooltip(const FSlateBrush* Brush, const FVector2D& PointerScreen)
{
	if (Brush)
	{
		TooltipBrush = *Brush;
		TooltipPointer = PointerScreen;
	}
	else
	{
		TooltipPointer.Reset();
	}
	if (const TSharedPtr<SWidget> Slate = GetCachedWidget())
	{
		Slate->Invalidate(EInvalidateWidgetReason::Paint);
	}
}

int32 UAcRetailUiHostWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const double Units = Scale > 0.0f ? 1.0 / Scale : 1.0;
	int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements,
		LayerId, InWidgetStyle, bParentEnabled);
	// Desktop-space pointer coordinates use the widget's tick geometry even in an embedded editor viewport.
	const FGeometry& Tick = GetCachedGeometry();
	if (TooltipPointer)
	{
		// Over every window: one texel per screen pixel, kept inside the canvas (the viewport).
		const FVector2D Size = TooltipBrush.ImageSize * Units;
		// #5627: desktop pointer and tick geometry share a space. Paint geometry uses the window's space.
		const FVector2D Corner = FAcRetailTooltipDisplay::Place(Tick.AbsoluteToLocal(*TooltipPointer), Size,
			FVector2D::ZeroVector, Tick.GetLocalSize(), FAcRetailTooltipDisplay::PointerOffset * Units);
		FSlateDrawElement::MakeBox(OutDrawElements, ++Layer,
			AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Corner)), &TooltipBrush);
	}
	if (DragIcon)
	{
		const FVector2D Size = DragBrush.ImageSize * Units;
		const FVector2D Corner = Tick.AbsoluteToLocal(DragPointer) - Size * 0.5;
		FSlateDrawElement::MakeBox(OutDrawElements, ++Layer,
			AllottedGeometry.ToPaintGeometry(Size, FSlateLayoutTransform(Corner)), &DragBrush);
	}
	return Layer;
}
