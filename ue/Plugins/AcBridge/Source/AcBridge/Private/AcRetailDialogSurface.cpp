#include "AcRetailDialogSurface.h"

#include "AcAudioDomain.h"
#include "AcCore/AcUiDialog.h"
#include "AcHudPanel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/SizeBox.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"

TSharedRef<SWidget> UAcRetailDialogSurface::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		// The surface and its canvas cover the dialog's screen-sized root: neither takes the pointer itself.
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailDialogCanvas"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		WindowImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailDialogImage"));
		WindowImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UCanvasPanelSlot* ImageSlot = Canvas->AddChildToCanvas(WindowImage))
		{
			ImageSlot->SetAutoSize(true);
		}
		BoxBlocker = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("RetailDialogBox"));
		// The one part of the surface the pointer hits: a press there bubbles to this widget's own handlers, and the
		// rest of the screen-sized root lets the world have it.
		BoxBlocker->SetVisibility(ESlateVisibility::Visible);
		Canvas->AddChildToCanvas(BoxBlocker);
	}
	return Super::RebuildWidget();
}

bool UAcRetailDialogSurface::ShowDialog(UAcRetailUiDomain& Host, const IAcOriginalViewUiAppearance& Appearance,
	uint32 RootKey, const FString& Text)
{
	if (!Window || ShownAppearance != &Appearance || ShownRoot != RootKey)
	{
		Window = Appearance.CreateRetailWindow(AcCore::UiDialogLayoutId, RootKey);
		ShownAppearance = &Appearance;
		ShownRoot = RootKey;
		bPressed = false;
	}
	if (!Window || !Window->SetDialogText(Text))
	{
		HideDialog();
		return false;
	}
	const FVector2D Size = Window->GetBrush().ImageSize;
	HostedOn = &Host;
	Host.HostDialog(*this, FIntPoint(FMath::RoundToInt32(Size.X), FMath::RoundToInt32(Size.Y)));
	Present();
	ForceLayoutPrepass();
	// Mattekar's HUD is hidden here, and with it every HUD blocker: the box holds the world's press itself.
	UAcHudPanel::RegisterRetailPointerBlocker(BoxBlocker);
	return true;
}

void UAcRetailDialogSurface::Sync(UAcRetailUiDomain* Host, const IAcOriginalViewUiAppearance* Appearance, bool bShow,
	uint32 RootKey, const FString& Text)
{
	if (!Host || !Appearance || !bShow)
	{
		HideDialog();
		return;
	}
	if (HostedOn == Host && ShownAppearance == Appearance && ShownRoot == RootKey &&
		ShownText.Equals(Text, ESearchCase::CaseSensitive))
	{
		return;
	}
	ShownText = Text;
	ShowDialog(*Host, *Appearance, RootKey, Text);
}

void UAcRetailDialogSurface::HideDialog()
{
	ShownText.Reset();
	CancelPointer();
	UAcHudPanel::UnregisterRetailPointerBlocker(BoxBlocker);
	if (HostedOn)
	{
		HostedOn->ReleaseWindow(*this);
		HostedOn = nullptr;
	}
	ShownAppearance = nullptr;
	Window.Reset();
}

void UAcRetailDialogSurface::NativeDestruct()
{
	UAcHudPanel::UnregisterRetailPointerBlocker(BoxBlocker);
	Super::NativeDestruct();
}

void UAcRetailDialogSurface::Present()
{
	if (!Window || !WindowImage)
	{
		return;
	}
	FSlateBrush Brush = Window->GetBrush();
	const float Units = 1.0f / GetHostedViewportScale();
	// The brush keeps the viewport-scaled size when Slate rebuilds the image.
	Brush.ImageSize = Brush.ImageSize * Units;
	WindowImage->SetBrush(Brush);
	FIntRect Box;
	UCanvasPanelSlot* BoxSlot = BoxBlocker ? Cast<UCanvasPanelSlot>(BoxBlocker->Slot) : nullptr;
	if (BoxSlot && Window->FindElementRect(AcCore::UiDialogBox, Box))
	{
		BoxSlot->SetPosition(FVector2D(Box.Min) * Units);
		BoxSlot->SetSize(FVector2D(Box.Size()) * Units);
	}
}

void UAcRetailDialogSurface::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (Window)
	{
		Window->UpdatePointer(FPlatformTime::Seconds());
		Present();
	}
}

float UAcRetailDialogSurface::GetHostedViewportScale() const
{
	// The wrapper belongs to the viewport host's widget tree.
	const UPanelWidget* Frame = GetParent();
	const float Scale = Frame ? UWidgetLayoutLibrary::GetViewportScale(Frame) : 1.0f;
	return Scale > 0.0f ? Scale : 1.0f;
}

FIntPoint UAcRetailDialogSurface::ToWindowPixel(const FVector2D& ScreenPosition) const
{
	const FVector2D Local = GetCachedGeometry().AbsoluteToLocal(ScreenPosition);
	const float Scale = GetHostedViewportScale();
	return FIntPoint(FMath::FloorToInt32(Local.X * Scale), FMath::FloorToInt32(Local.Y * Scale));
}

bool UAcRetailDialogSurface::IsOverBox(const FIntPoint& Pixel) const
{
	FIntRect Box;
	return Window && Window->FindElementRect(AcCore::UiDialogBox, Box) && Box.Contains(Pixel);
}

FReply UAcRetailDialogSurface::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FIntPoint Pixel = ToWindowPixel(InMouseEvent.GetScreenSpacePosition());
	// The root covers the screen, but only the dialog's box is the player's to press.
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !IsOverBox(Pixel))
	{
		return FReply::Unhandled();
	}
	Window->MovePointer(Pixel);
	const uint32 Captured = Window->PressPointer(FPlatformTime::Seconds());
	if (OnClicked && Window->HasEnabledButtonPress())
	{
		if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
		{
			Audio->PlayNativeOriginalViewInterfaceSound(EAcInterfaceSoundCue::ButtonPress);
		}
	}
	bPressed = true;
	Present();
	return Captured != 0 ? FReply::Handled().CaptureMouse(TakeWidget()) : FReply::Handled();
}

FReply UAcRetailDialogSurface::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
	const FPointerEvent& InMouseEvent)
{
	return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcRetailDialogSurface::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton || !Window || !bPressed)
	{
		return FReply::Unhandled();
	}
	Window->MovePointer(ToWindowPixel(InMouseEvent.GetScreenSpacePosition()));
	const uint32 Clicked = Window->ReleasePointer();
	bPressed = false;
	Present();
	if (Clicked != 0 && OnClicked)
	{
		OnClicked(Clicked);
	}
	return FReply::Handled().ReleaseMouseCapture();
}

FReply UAcRetailDialogSurface::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (Window)
	{
		Window->MovePointer(ToWindowPixel(InMouseEvent.GetScreenSpacePosition()));
		Present();
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UAcRetailDialogSurface::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	if (!HasMouseCapture())
	{
		CancelPointer();
	}
	Super::NativeOnMouseLeave(InMouseEvent);
}

void UAcRetailDialogSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	CancelPointer();
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcRetailDialogSurface::CancelPointer()
{
	if (!Window)
	{
		return;
	}
	Window->LeavePointer();
	if (bPressed)
	{
		Window->ReleasePointer();
		bPressed = false;
	}
	Present();
}
