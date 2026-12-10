#include "AcRetailWindowSurface.h"

#include "AcInputActionCatalog.h"
#include "AcAudioDomain.h"
#include "AcCursorLeasedDragOperation.h"
#include "AcHudPanel.h"
#include "AcOriginalViewUiAppearance.h"
#include "AcRetailPointerPixel.h"
#include "AcRetailUiCrawlDiagnostics.h"
#include "AcRetailUiHostWidget.h"
#include "AcUiFocusPolicy.h"
#include "Blueprint/DragDropOperation.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "MattekarSettingsSubsystem.h"
#include "Rendering/DrawElements.h"
#include "Slate/SObjectWidget.h"

static UMattekarSettingsSubsystem* FindSettings(const UWidget& Widget)
{
	UGameInstance* GameInstance = Widget.GetGameInstance();
	return GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
}

void UAcRetailWindowSurface::BeginKeyboardEdit()
{
	if (!bKeyboardEdit)
	{
		bKeyboardEdit = true;
		bFocusableBeforeEdit = IsFocusable();
		SetIsFocusable(true);
		// A key normally hands focus back to the game first (ADR 0046's focus policy); the box keeps it, and the shell's
		// Escape asks the box before it closes a window or opens the System Menu.
		AcUiFocusPolicy::RegisterKeyboardOwner(TakeWidget());
		if (UMattekarSettingsSubsystem* Settings = FindSettings(*this))
		{
			Settings->RegisterEscapeDismissable(this);
		}
	}
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetKeyboardFocus(TakeWidget(), EFocusCause::Mouse);
	}
}

bool UAcRetailWindowSurface::IsFocusedKeyboardEdit()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused || Focused->GetType() != TEXT("SObjectWidget"))
	{
		return false;
	}
	const UAcRetailWindowSurface* Surface = Cast<UAcRetailWindowSurface>(
		StaticCastSharedPtr<SObjectWidget>(Focused)->GetWidgetObject());
	return Surface && Surface->bKeyboardEdit;
}

void UAcRetailWindowSurface::EndKeyboardEdit()
{
	if (!bKeyboardEdit)
	{
		return;
	}
	// Focus goes back to the game, as a press on the world gives it; losing it stops the keeping.
	if (FSlateApplication::IsInitialized() && HasAnyUserFocus())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
	}
	StopKeepingKeyboard();
}

void UAcRetailWindowSurface::StopKeepingKeyboard()
{
	if (!bKeyboardEdit)
	{
		return;
	}
	bKeyboardEdit = false;
	SetIsFocusable(bFocusableBeforeEdit);
	if (const TSharedPtr<SWidget> Widget = GetCachedWidget())
	{
		AcUiFocusPolicy::UnregisterKeyboardOwner(Widget.ToSharedRef());
	}
	if (UMattekarSettingsSubsystem* Settings = FindSettings(*this))
	{
		Settings->UnregisterEscapeDismissable(this);
	}
}

bool UAcRetailWindowSurface::DismissForEscape()
{
	// The shell reads Escape before Slate routes it, so the box hears it here as the key it is.
	return bKeyboardEdit && OnEditKey && OnEditKey(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
}

void UAcRetailWindowSurface::Bind(TSharedPtr<IAcOriginalViewRetailWindow> InWindow)
{
	// The owners bind every frame: the same window keeps its press, so the release still clicks and lets go.
	if (InWindow == Window)
	{
		return;
	}
	// Its tooltips come from its own art (another window's templates may not match).
	Tooltip.ClearTemplates(*this);
	NoteHoveredSlot(0u, INDEX_NONE);
	// Another window (or none) ends the press on the old one: a held button hears its release.
	if (bPressing && Window)
	{
		Window->LeavePointer();
		Window->ReleasePointer();
	}
	ReleaseButton();
	EndHold(true);
	SetViewportFigure(nullptr, {});
	Window = MoveTemp(InWindow);
	DragList = 0;
	DragIndex = INDEX_NONE;
	bPressing = false;
	PressedSlotList = 0u;
	PressedSlotIndex = INDEX_NONE;
}

TSharedRef<SWidget> UAcRetailWindowSurface::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailWindowCanvas"));
		WidgetTree->RootWidget = Canvas;
		WindowImage = WidgetTree->ConstructWidget<UImage>(UImage::StaticClass(), TEXT("RetailWindowImage"));
		WindowImage->SetVisibility(ESlateVisibility::HitTestInvisible);
		if (UCanvasPanelSlot* ImageSlot = Canvas->AddChildToCanvas(WindowImage))
		{
			ImageSlot->SetAutoSize(true);
		}
		// The whole window takes the pointer, as retail's does.
		SetVisibility(ESlateVisibility::Visible);
	}
	return Super::RebuildWidget();
}

void UAcRetailWindowSurface::Present()
{
	if (!Window || !WindowImage)
	{
		return;
	}
	FSlateBrush Brush = Window->GetBrush();
	// Keep the viewport-scaled size on the brush when Slate rebuilds the image on reattach.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	Brush.ImageSize = Brush.ImageSize / (Scale > 0.0f ? Scale : 1.0f);
	WindowImage->SetBrush(Brush);
	SyncBlocking();
}

void UAcRetailWindowSurface::SetViewportFigure(UTextureRenderTarget2D* Figure, const FIntRect& Rect)
{
	if (ViewportFigure == Figure && ViewportFigureRect == Rect)
	{
		return;
	}
	ViewportFigure = Figure;
	ViewportFigureRect = Rect;
	ViewportFigureBrush.SetResourceObject(Figure);
	ViewportFigureBrush.DrawAs = ESlateBrushDrawType::Image;
	Invalidate(EInvalidateWidgetReason::Paint);
}

void UAcRetailWindowSurface::SetPopup(UAcRetailWindowSurface* Popup, const FIntPoint& Origin)
{
	if (Popup && !Popup->Window)
	{
		Popup = nullptr;
	}
	if (PopupSurface && PopupSurface != Popup)
	{
		PopupSurface->RemoveFromParent();
	}
	PopupSurface = Popup;
	PopupOrigin = Origin;
	if (!Popup)
	{
		return;
	}
	if (!Canvas)
	{
		TakeWidget();
	}
	UCanvasPanelSlot* PopupSlot = Cast<UCanvasPanelSlot>(Popup->Slot);
	if (!PopupSlot || Popup->GetParent() != Canvas)
	{
		PopupSlot = Canvas->AddChildToCanvas(Popup);
	}
	if (PopupSlot)
	{
		// Attaching builds and retains the Slate image. Populate it before the next prepass and paint.
		Popup->Present();
		// Size and position use the same pixel scale as the image and the pointer hit area.
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
		const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
		PopupSlot->SetAutoSize(false);
		PopupSlot->SetSize(Popup->Window->GetBrush().ImageSize * Units);
		PopupSlot->SetPosition(FVector2D(Origin) * Units);
		PopupSlot->SetZOrder(1);
	}
}

void UAcRetailWindowSurface::SyncBlocking()
{
	// The blockers count by their own visibility; the host hides a window by its frame (its saved visibility), so a
	// hidden frame lets go too.
	const UWidget* Frame = GetParent();
	const bool bShown = Window.IsValid() && GetVisibility() != ESlateVisibility::Collapsed &&
		GetVisibility() != ESlateVisibility::Hidden && (!Frame || Frame->IsVisible());
	if (bShown == bBlocking)
	{
		return;
	}
	bBlocking = bShown;
	if (bShown)
	{
		UAcHudPanel::RegisterRetailPointerBlocker(this);
	}
	else
	{
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
	}
}

void UAcRetailWindowSurface::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (Window)
	{
		// A held button's repeats and its media run on the window's clock.
		const double Now = FPlatformTime::Seconds();
		Window->UpdatePointer(Now);
		UpdateTooltip(Now);
	}
}

void UAcRetailWindowSurface::NoteHoveredSlot(uint32 ListId, int32 Index)
{
	if (ListId == HoveredSlotList && Index == HoveredSlotIndex)
	{
		return;
	}
	HoveredSlotList = ListId;
	HoveredSlotIndex = Index;
	if (OnSlotHovered)
	{
		OnSlotHovered(ListId, Index);
	}
}

void UAcRetailWindowSurface::UpdateTooltip(double Now)
{
	// CheckTooltip starts none while an element holds the pointer's capture.
	const bool bHeld = bPressing || bHolding || PressedSlotList != 0u;
	Tooltip.UpdateFromWindow(*this, bHeld ? nullptr : Window.Get(), Now);
}

int32 UAcRetailWindowSurface::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
#if WITH_EDITOR
	FAcRetailUiCrawl::RecordPaint(*this, AllottedGeometry, FVector2D(Args.GetWindowToDesktopTransform()));
#endif
	int32 Layer = Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);
	const FSlateBrush* Foreground = Window ? Window->GetViewportForeground() : nullptr;
	if (ViewportFigure || Foreground)
	{
		const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
		const float ToUnits = Scale > 0.0f ? 1.0f / Scale : 1.0f;
		if (ViewportFigure)
		{
			const FSlateLayoutTransform Position(FVector2D(ViewportFigureRect.Min) * ToUnits);
			const FVector2D Size = FVector2D(ViewportFigureRect.Size()) * ToUnits;
			FSlateDrawElement::MakeBox(OutDrawElements, ++Layer, AllottedGeometry.ToPaintGeometry(Size, Position),
				&ViewportFigureBrush, ESlateDrawEffect::PreMultipliedAlpha | ESlateDrawEffect::NoGamma);
		}
		if (Foreground)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, ++Layer,
				AllottedGeometry.ToPaintGeometry(Foreground->ImageSize * ToUnits, FSlateLayoutTransform()), Foreground);
		}
	}
	return Tooltip.Paint(*this, AllottedGeometry, OutDrawElements, Layer);
}

void UAcRetailWindowSurface::NativeDestruct()
{
	EndHold(true);
	StopKeepingKeyboard();
	Tooltip.Reset(*this);
	NoteHoveredSlot(0u, INDEX_NONE);
	if (bBlocking)
	{
		bBlocking = false;
		UAcHudPanel::UnregisterRetailPointerBlocker(this);
	}
	Super::NativeDestruct();
}

FIntPoint UAcRetailWindowSurface::ToWindowPixel(const FGeometry& Geometry, const FVector2D& ScreenPosition) const
{
	// Pointer events carry the current paint transform, including a creator's ScaleBox.
	// Cached tick geometry can precede that transform and hit a different control.
	return AcRetailPointer::ToWindowPixel(Geometry.AbsoluteToLocal(ScreenPosition), UWidgetLayoutLibrary::GetViewportScale(this));
}

FReply UAcRetailWindowSurface::TryPressEdit(const FIntPoint& Pixel)
{
	// An edit field takes focus on a press. A press elsewhere ends the edit and continues normally.
	if (OnEditPressed && OnEditPressed(Pixel))
	{
		return bKeyboardEdit ? FReply::Handled().SetUserFocus(TakeWidget(), EFocusCause::Mouse) : FReply::Handled();
	}
	return FReply::Unhandled();
}

FReply UAcRetailWindowSurface::PressWindowButton(const FIntPoint& Pixel)
{
	Window->MovePointer(Pixel);
	PressedButton = Window->PressPointer(FPlatformTime::Seconds());
	bPressing = PressedButton != 0u;
	if (!bPressing)
	{
		return FReply::Unhandled();
	}
	if (OnButtonClicked && Window->HasEnabledButtonPress())
	{
		if (UAcAudioDomain* Audio = UAcAudioDomain::FindInterfaceAudio(*this))
		{
			Audio->PlayNativeOriginalViewInterfaceSound(EAcInterfaceSoundCue::ButtonPress);
		}
	}
	if (OnButtonPressed)
	{
		OnButtonPressed(PressedButton);
	}
	return FReply::Handled().CaptureMouse(TakeWidget());
}

FReply UAcRetailWindowSurface::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const FKey Button = InMouseEvent.GetEffectingButton();
	if (AcInputActionCatalog::IsAuxiliaryMouseButton(Button) && IsCapturingBinding() && OnEditKey)
	{
		const FKeyEvent KeyEvent(Button, InMouseEvent.GetModifierKeys(), InMouseEvent.GetUserIndex(), false, 0, 0);
		OnEditKey(KeyEvent);
		return FReply::Handled();
	}
	// A press puts the tooltip away until the pointer next moves.
	Tooltip.Reset(*this);
	if (!Window)
	{
		return FReply::Handled();
	}
	const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		// Another button's press takes the same hit test: the owner first, then, where nothing of this window takes it,
		// the window beneath.
		if (OnRightPressed && InMouseEvent.GetEffectingButton() == EKeys::RightMouseButton && OnRightPressed(Pixel))
		{
			return FReply::Handled();
		}
		if (!Window->TakesPointerAt(Pixel))
		{
			if (FReply Reply = PassPress(InMouseEvent); Reply.IsEventHandled())
			{
				return Reply;
			}
		}
		return FReply::Handled();
	}
	DragList = 0;
	DragIndex = INDEX_NONE;
	if (FReply Reply = TryPressEdit(Pixel); Reply.IsEventHandled())
	{
		return Reply;
	}
	if (OnHold && OnHold(Pixel))
	{
		bHolding = true;
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	// An item slot acts on the press, as retail's item list does.
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (Window->FindItemSlotAt(Pixel, ListId, Index))
	{
		if (OnSlotEditPressed && OnSlotEditPressed(ListId, Index, Pixel))
		{
			return FReply::Handled().SetUserFocus(TakeWidget(), EFocusCause::Mouse);
		}
		if (OnSlotPressed)
		{
			OnSlotPressed(ListId, Index);
		}
		if (OnSlotDrag || OnSlotClicked)
		{
			// The press may become a click of the slot (released over it), or a drag of its item once the pointer moves.
			FReply Reply = FReply::Handled();
			if (OnSlotClicked)
			{
				PressedSlotList = ListId;
				PressedSlotIndex = Index;
				Reply = Reply.CaptureMouse(TakeWidget());
			}
			if (OnSlotDrag)
			{
				DragList = ListId;
				DragIndex = Index;
				Reply = Reply.DetectDrag(TakeWidget(), EKeys::LeftMouseButton);
			}
			return Reply;
		}
		return FReply::Handled();
	}
	if (FReply Reply = PressWindowButton(Pixel); Reply.IsEventHandled())
	{
		return Reply;
	}
	// A press on no button, tab or slot: the owner can read the element under it (for example, a menu).
	if (OnPressed && OnPressed(Pixel))
	{
		return FReply::Handled();
	}
	// Nothing of this window takes the point: retail's hit test goes on to the window beneath.
	if (!Window->TakesPointerAt(Pixel))
	{
		if (FReply Reply = PassPress(InMouseEvent); Reply.IsEventHandled())
		{
			return Reply;
		}
	}
	// Over the window, the press stays from the world either way.
	return FReply::Handled();
}

FReply UAcRetailWindowSurface::PassPress(const FPointerEvent& Event)
{
	const UWidget* Frame = GetParent();
	UAcRetailUiHostWidget* Host = Frame ? Frame->GetTypedOuter<UAcRetailUiHostWidget>() : nullptr;
	return Host ? Host->PassPointerDown(*this, Event) : FReply::Unhandled();
}

FReply UAcRetailWindowSurface::NativeOnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event)
{
	return OnEditCharacter && OnEditCharacter(Event.GetCharacter())
		? FReply::Handled() : Super::NativeOnKeyChar(Geometry, Event);
}

FReply UAcRetailWindowSurface::NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	return OnEditKey && OnEditKey(Event) ? FReply::Handled() : Super::NativeOnKeyDown(Geometry, Event);
}

FReply UAcRetailWindowSurface::NativeOnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event)
{
	return OnEditKeyUp && OnEditKeyUp(Event) ? FReply::Handled() : Super::NativeOnKeyUp(Geometry, Event);
}

void UAcRetailWindowSurface::NativeOnFocusLost(const FFocusEvent& Event)
{
	// Focus moved on (a press elsewhere, another window, the application going inactive): a box's edit ends there.
	StopKeepingKeyboard();
	if (OnEditFocusLost)
	{
		OnEditFocusLost();
	}
	Super::NativeOnFocusLost(Event);
}

FReply UAcRetailWindowSurface::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (PressedSlotList != 0u && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		// A slot press released over the same slot, with no drag started from it, clicks it.
		const uint32 PressedList = PressedSlotList;
		const int32 PressedIndex = PressedSlotIndex;
		PressedSlotList = 0u;
		PressedSlotIndex = INDEX_NONE;
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		if (Window && OnSlotClicked && Window->FindItemSlotAt(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()), ListId, Index) &&
			ListId == PressedList && Index == PressedIndex)
		{
			OnSlotClicked(ListId, Index);
		}
		DragList = 0;
		DragIndex = INDEX_NONE;
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Handled();
	}
	DragList = 0;
	DragIndex = INDEX_NONE;
	if (bHolding)
	{
		EndHold(false);
		return FReply::Handled().ReleaseMouseCapture();
	}
	if (!bPressing || !Window)
	{
		// A press the window ended (it was rebound) still lets the mouse go.
		return FReply::Handled().ReleaseMouseCapture();
	}
	bPressing = false;
	Window->MovePointer(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()));
	// A button clicks when it is released over itself and is not ghosted.
	const uint32 Clicked = Window->ReleasePointer();
	ReleaseButton();
	if (Clicked != 0u && OnButtonClicked)
	{
		OnButtonClicked(Clicked);
	}
	return FReply::Handled().ReleaseMouseCapture();
}

void UAcRetailWindowSurface::ReleaseButton()
{
	const uint32 Released = PressedButton;
	PressedButton = 0;
	if (Released != 0u && OnButtonReleased)
	{
		OnButtonReleased(Released);
	}
}

void UAcRetailWindowSurface::EndHold(bool bCancelled)
{
	const bool bWasHeld = bHolding;
	bHolding = false;
	if (bWasHeld && OnHeldEnded)
	{
		OnHeldEnded(bCancelled);
	}
}

void UAcRetailWindowSurface::NativeOnDragDetected(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent,
	UDragDropOperation*& OutOperation)
{
	Tooltip.Reset(*this);
	const uint32 ListId = DragList;
	const int32 Index = DragIndex;
	DragList = 0;
	DragIndex = INDEX_NONE;
	// A press that became a drag clicks nothing on its release.
	PressedSlotList = 0u;
	PressedSlotIndex = INDEX_NONE;
	OutOperation = Window && OnSlotDrag && Index != INDEX_NONE ? OnSlotDrag(ListId, Index) : nullptr;
	if (UAcCursorLeasedDragOperation* Drag = Cast<UAcCursorLeasedDragOperation>(OutOperation))
	{
		Drag->StartRetailDrag(GetWorld(), InMouseEvent.GetScreenSpacePosition());
	}
}

FReply UAcRetailWindowSurface::NativeOnMouseButtonDoubleClick(const FGeometry& InGeometry,
	const FPointerEvent& InMouseEvent)
{
	// Dedicated gestures such as taking loot get the double-click first.
	const bool bLeftButton = InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton;
	uint32 ListId = 0;
	int32 Index = INDEX_NONE;
	if (Window && OnSlotDoubleClicked && bLeftButton &&
		Window->FindItemSlotAt(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()), ListId, Index))
	{
		OnSlotDoubleClicked(ListId, Index);
		return FReply::Handled();
	}
	if (Window && OnDoubleClicked && bLeftButton &&
		OnDoubleClicked(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition())))
	{
		return FReply::Handled();
	}
	const FReply Reply = Super::NativeOnMouseButtonDoubleClick(InGeometry, InMouseEvent);
	if (Window && bLeftButton && !Reply.IsEventHandled())
	{
		// Slate delivers the second press of a fast pair only as a double-click.
		// Take ordinary button capture here so its release can click as usual.
		return NativeOnMouseButtonDown(InGeometry, InMouseEvent);
	}
	return Reply;
}

FReply UAcRetailWindowSurface::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// A notch forward scrolls the list under the pointer a line toward its top (a list with a vertical scrollbar).
	const float Delta = InMouseEvent.GetWheelDelta();
	if (Window && Delta != 0.0f)
	{
		Window->MovePointer(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()));
		if (Window->WheelPointer(Delta > 0.0f ? 1 : -1))
		{
			return FReply::Handled();
		}
	}
	return Super::NativeOnMouseWheel(InGeometry, InMouseEvent);
}

FReply UAcRetailWindowSurface::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (bHolding && OnHeldMove)
	{
		OnHeldMove(ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition()));
		return FReply::Handled();
	}
	if (Window)
	{
		const FIntPoint Pixel = ToWindowPixel(InGeometry, InMouseEvent.GetScreenSpacePosition());
		Window->MovePointer(Pixel);
		uint32 ListId = 0;
		int32 Index = INDEX_NONE;
		Window->FindItemSlotAt(Pixel, ListId, Index);
		NoteHoveredSlot(ListId, Index);
		// A held button keeps the tooltip away (no tooltip starts while a press holds the pointer).
		if (InMouseEvent.GetPressedButtons().IsEmpty())
		{
			Tooltip.TrackPointer(*this, InMouseEvent.GetScreenSpacePosition(), FPlatformTime::Seconds());
		}
	}
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

void UAcRetailWindowSurface::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	Tooltip.Reset(*this);
	NoteHoveredSlot(0u, INDEX_NONE);
	if (Window && !bPressing)
	{
		Window->LeavePointer();
	}
	Super::NativeOnMouseLeave(InMouseEvent);
}

void UAcRetailWindowSurface::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	EndHold(true);
	PressedSlotList = 0u;
	PressedSlotIndex = INDEX_NONE;
	if (bPressing && Window)
	{
		// A press that ends without its release clicks nothing.
		bPressing = false;
		Window->LeavePointer();
		Window->ReleasePointer();
		ReleaseButton();
	}
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

bool UAcRetailWindowSurface::NativeOnDragOver(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	if (InOperation && OnDragOver && OnDragOver(*InOperation, ToWindowPixel(InGeometry, InDragDropEvent.GetScreenSpacePosition())))
	{
		return true;
	}
	return Super::NativeOnDragOver(InGeometry, InDragDropEvent, InOperation);
}

void UAcRetailWindowSurface::NativeOnDragCancelled(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	if (InOperation && OnDragCancelled)
	{
		OnDragCancelled(*InOperation, InDragDropEvent.GetEffectingButton() == EKeys::LeftMouseButton);
	}
	Super::NativeOnDragCancelled(InDragDropEvent, InOperation);
}

void UAcRetailWindowSurface::NativeOnDragLeave(const FDragDropEvent& InDragDropEvent, UDragDropOperation* InOperation)
{
	if (OnDragLeave)
	{
		OnDragLeave();
	}
	Super::NativeOnDragLeave(InDragDropEvent, InOperation);
}

bool UAcRetailWindowSurface::NativeOnDrop(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent,
	UDragDropOperation* InOperation)
{
	if (InOperation && OnDrop && OnDrop(*InOperation, ToWindowPixel(InGeometry, InDragDropEvent.GetScreenSpacePosition())))
	{
		return true;
	}
	return Super::NativeOnDrop(InGeometry, InDragDropEvent, InOperation);
}
