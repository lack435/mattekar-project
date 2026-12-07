#include "AcRadarRetailSurface.h"

#include "AcHudPanel.h"
#include "AcRadar.h"
#include "AcRadarRetailLayout.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailPointerPixel.h"
#include "AcRetailUiDomain.h"
#include "AcUiModel.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SWidget.h"

void UAcRadarRetailSurface::Bind(UAcRadarWidget& InOwner, TSharedPtr<IAcOriginalViewRetailWindow> InWindow,
	TSharedPtr<IAcOriginalViewRetailWindow> InTooltip)
{
	PointerPosition.Reset();
	Tooltip.ClearTemplates(*this);
	Owner = &InOwner;
	Window = MoveTemp(InWindow);
	TooltipWindow = MoveTemp(InTooltip);
}

TSharedRef<SWidget> UAcRadarRetailSurface::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailRadarCanvas"));
		WidgetTree->RootWidget = Canvas;
		WindowImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailRadarImage"));
		WindowImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UCanvasPanelSlot* ImageSlot = Canvas->AddChildToCanvas(WindowImage))
		{
			ImageSlot->SetAutoSize(true);
		}
		// Retail's move handle and lock button; they draw nothing of their own.
		MoveHandle = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("RetailRadarMoveHandle"));
		MoveHandle->SetBrushColor(FLinearColor::Transparent);
		Canvas->AddChildToCanvas(MoveHandle);
		LockHandle = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("RetailRadarLockButton"));
		LockHandle->SetBrushColor(FLinearColor::Transparent);
		LockHandle->SetVisibility(ESlateVisibility::Collapsed);
		Canvas->AddChildToCanvas(LockHandle);
	}
	return Super::RebuildWidget();
}

UWidget* UAcRadarRetailSurface::GetMoveHandle() const
{
	return MoveHandle;
}

void UAcRadarRetailSurface::PlaceHandle(UBorder& Handle, const FIntRect* Rect, float Units)
{
	if (UCanvasPanelSlot* HandleSlot = Cast<UCanvasPanelSlot>(Handle.Slot))
	{
		HandleSlot->SetPosition(Rect ? FVector2D(Rect->Min) * Units : FVector2D::ZeroVector);
		HandleSlot->SetSize(Rect ? FVector2D(Rect->Size()) * Units : FVector2D::ZeroVector);
	}
}

void UAcRadarRetailSurface::Present(const FAcUiRadarState& Radar)
{
	if (!Window || !WindowImage || !MoveHandle || !LockHandle)
	{
		return;
	}
	const FSlateBrush& Brush = Window->GetBrush();
	WindowImage->SetBrush(Brush);
	// One texel per screen pixel, whatever the viewport's UI scale.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
	PresentedSize = Brush.ImageSize * Units;
	WindowImage->SetDesiredSizeOverride(PresentedSize);
	const bool bHosted = Owner && Owner->GetRetailHost();
	FIntRect Handle;
	const bool bHandle = Window->FindElementRect(AcRadarRetail::MoveHandle, Handle);
	PlaceHandle(*MoveHandle, bHandle ? &Handle : nullptr, Units);
	// On the host the window's own controls drag it (UAcRetailWindowControls).
	MoveHandle->SetVisibility(bHosted ? ESlateVisibility::Collapsed : ESlateVisibility::Visible);
	FIntRect Lock;
	const bool bLock = Window->FindElementRect(AcRadarRetail::LockButton, Lock);
	PlaceHandle(*LockHandle, bLock ? &Lock : nullptr, Units);
	SyncHostedLockButton(bHosted && bLock);
	UpdateContactHover(Radar);
}

int32 UAcRadarRetailSurface::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);
	return Tooltip.Paint(*this, AllottedGeometry, OutDrawElements, Layer);
}

void UAcRadarRetailSurface::ClearContactHover()
{
	PointerPosition.Reset();
	Tooltip.Reset(*this);
}

void UAcRadarRetailSurface::TrackContactPointer(const FVector2D& ScreenPosition)
{
	PointerPosition = ScreenPosition;
	Tooltip.TrackPointer(*this, ScreenPosition, FPlatformTime::Seconds());
}

void UAcRadarRetailSurface::UpdateContactHover(const FAcUiRadarState& Radar)
{
	// The retail tooltip manager's display (FAcRetailTooltipDisplay) over the blip under the pointer, with its name.
	int32 Index = INDEX_NONE;
	const FAcUiRadarContact* Contact = TooltipWindow && PointerPosition &&
		Window->FindRadarContactAt(ToWindowPixel(*PointerPosition), Index) && Radar.Contacts.IsValidIndex(Index)
		? &Radar.Contacts[Index] : nullptr;
	const int64 Object = Contact && !Contact->Name.IsEmpty() ? Contact->ObjectIid : 0;
	Tooltip.Update(*this, static_cast<uint64>(Object), Contact ? Contact->Name : FString(), TooltipWindow.Get(),
		AcRadarRetail::TooltipText, FAcRetailTooltipDisplay::DefaultHoverDelay, FPlatformTime::Seconds());
}

void UAcRadarRetailSurface::SyncHostedLockButton(bool bShown)
{
	if (!LockHandle || bShown == bLockBlocking)
	{
		return;
	}
	// The world's press is held by the button's own visibility (UAcHudPanel's retail blockers).
	bLockBlocking = bShown;
	LockHandle->SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (bShown)
	{
		UAcHudPanel::RegisterRetailPointerBlocker(LockHandle);
	}
	else
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(LockHandle);
	}
}

FIntPoint UAcRadarRetailSurface::ToWindowPixel(const FVector2D& ScreenPosition) const
{
	const FVector2D Local = GetCachedGeometry().AbsoluteToLocal(ScreenPosition);
	return AcRetailPointer::ToWindowPixel(Local, UWidgetLayoutLibrary::GetViewportScale(this));
}

void UAcRadarRetailSurface::NativeOnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	TrackContactPointer(InMouseEvent.GetScreenSpacePosition());
	Super::NativeOnMouseEnter(InGeometry, InMouseEvent);
}

void UAcRadarRetailSurface::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	ClearContactHover();
	Super::NativeOnMouseLeave(InMouseEvent);
}

FReply UAcRadarRetailSurface::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	TrackContactPointer(InMouseEvent.GetScreenSpacePosition());
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcRadarRetailSurface::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// gmRadarUI: a click with any button on a blip the pointer is within six pixels of selects its object.
	int32 Contact = INDEX_NONE;
	if (Owner && Window && Window->FindRadarContactAt(ToWindowPixel(InMouseEvent.GetScreenSpacePosition()), Contact))
	{
		ClearContactHover();
		Owner->SelectRetailContact(Contact);
		return FReply::Handled();
	}
	// The lock button, on the retail UI host: a left click turns retail's UI lock.
	if (bLockBlocking && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		LockHandle->GetCachedGeometry().IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
	{
		bLockPressed = true;
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcRadarRetailSurface::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
	const FPointerEvent& InMouseEvent)
{
	// Slate delivers the second press of a quick pair here instead of MouseButtonDown.
	return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcRadarRetailSurface::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bLockPressed || InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
	}
	bLockPressed = false;
	// A button clicks when it is released over itself.
	UAcRetailUiDomain* Host = Owner ? Owner->GetRetailHost() : nullptr;
	if (Host && bLockBlocking && LockHandle->GetCachedGeometry().IsUnderLocation(InMouseEvent.GetScreenSpacePosition()))
	{
		Host->ToggleUiLock();
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void UAcRadarRetailSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	bLockPressed = false;
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcRadarRetailSurface::NativeDestruct()
{
	ClearContactHover();
	SyncHostedLockButton(false);
	Super::NativeDestruct();
}
