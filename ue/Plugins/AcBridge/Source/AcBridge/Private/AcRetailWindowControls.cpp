#include "AcRetailWindowControls.h"

#include "AcCore/AcUiPanel.h"
#include "AcHudPanel.h"
#include "AcRetailPointerPixel.h"
#include "AcRetailUiDomain.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Engine/GameInstance.h"
#include "Input/Reply.h"
#include "InputCoreTypes.h"
#include "MattekarCursorSubsystem.h"

static uint32 RetailWindowBarCursor(uint32 Edge)
{
	switch (static_cast<AcCore::EUiWindowEdge>(Edge))
	{
	case AcCore::EUiWindowEdge::Move:
		return AC_CURSOR_ROLE_DRAG;
	case AcCore::EUiWindowEdge::Left:
	case AcCore::EUiWindowEdge::Right:
		return AC_CURSOR_ROLE_RESIZE_HORIZONTAL;
	case AcCore::EUiWindowEdge::Top:
	case AcCore::EUiWindowEdge::Bottom:
		return AC_CURSOR_ROLE_RESIZE_VERTICAL;
	case AcCore::EUiWindowEdge::TopLeft:
	case AcCore::EUiWindowEdge::BottomRight:
		return AC_CURSOR_ROLE_RESIZE_NWSE;
	case AcCore::EUiWindowEdge::TopRight:
	case AcCore::EUiWindowEdge::BottomLeft:
		return AC_CURSOR_ROLE_RESIZE_NESW;
	default:
		return AC_CURSOR_ROLE_UNKNOWN;
	}
}

void UAcRetailWindowControls::Bind(UAcRetailUiDomain& InHost, uint32 InElementId)
{
	if (ElementId != InElementId || CursorOwner.IsNone())
	{
		UpdateCursorRole(AC_CURSOR_ROLE_UNKNOWN);
		CursorOwner = FName(*FString::Printf(TEXT("cursor.retail_window.%08X"), InElementId));
	}
	Host = &InHost;
	ElementId = InElementId;
}

TSharedRef<SWidget> UAcRetailWindowControls::RebuildWidget()
{
	if (WidgetTree->RootWidget == nullptr)
	{
		Canvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RetailWindowControls"));
		Canvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
		WidgetTree->RootWidget = Canvas;
		SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	}
	return Super::RebuildWidget();
}

void UAcRetailWindowControls::ShowHandle(UBorder& Handle, bool bShown)
{
	// The world's press is held by the handles' own visibility (UAcHudPanel's retail blockers), so a hidden one lets go.
	Handle.SetVisibility(bShown ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	const TObjectKey<UBorder> Key(&Handle);
	if (bShown && !Blocking.Contains(Key))
	{
		Blocking.Add(Key);
		UAcHudPanel::RegisterRetailPointerBlocker(&Handle);
	}
	else if (!bShown && Blocking.Contains(Key))
	{
		Blocking.Remove(Key);
		UAcHudPanel::UnregisterRetailPointerBlocker(&Handle);
	}
}

void UAcRetailWindowControls::Sync(const TArray<FAcRetailWindowBar>& Bars, const FAcRetailWindowLimits& InLimits,
	bool bShown)
{
	Limits = InLimits;
	if (!bShown)
	{
		UpdateCursorRole(AC_CURSOR_ROLE_UNKNOWN);
	}
	if (!Canvas)
	{
		TakeWidget();
	}
	if (!Canvas)
	{
		return;
	}
	// One texel per screen pixel, whatever the viewport's UI scale.
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const float Units = Scale > 0.0f ? 1.0f / Scale : 1.0f;
	int32 Used = 0;
	HandleBars = Bars;
	for (const FAcRetailWindowBar& Bar : Bars)
	{
		if (!Handles.IsValidIndex(Used))
		{
			UBorder* Handle = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
			// It draws nothing: the window draws its bar.
			Handle->SetBrushColor(FLinearColor::Transparent);
			Canvas->AddChildToCanvas(Handle);
			Handles.Add(Handle);
		}
		UBorder& Handle = *Handles[Used++];
		if (UCanvasPanelSlot* HandleSlot = Cast<UCanvasPanelSlot>(Handle.Slot))
		{
			HandleSlot->SetPosition(FVector2D(Bar.Box.Min) * Units);
			HandleSlot->SetSize(FVector2D(Bar.Box.Size()) * Units);
		}
		ShowHandle(Handle, bShown && Bar.bVisible);
	}
	for (int32 Index = Used; Index < Handles.Num(); ++Index)
	{
		ShowHandle(*Handles[Index], false);
	}
}

FIntRect UAcRetailWindowControls::DraggedBox(const FPointerEvent& InMouseEvent) const
{
	// Absolute units to local units (the geometry's scale), then to screen pixels (the viewport's scale).
	const float Scale = UWidgetLayoutLibrary::GetViewportScale(this);
	const float GeometryScale = GetCachedGeometry().Scale;
	const FVector2D Travel =
		(InMouseEvent.GetScreenSpacePosition() - DragStart) / (GeometryScale > 0.0f ? GeometryScale : 1.0f) * Scale;
	const int32 TravelX = FMath::RoundToInt32(Travel.X);
	const int32 TravelY = FMath::RoundToInt32(Travel.Y);
	if (DragEdge == static_cast<uint32>(AcCore::EUiWindowEdge::Move))
	{
		const AcCore::FUiWindowCorner Corner = AcCore::DragUiWindow({DragBox.Min.X, DragBox.Min.Y}, TravelX, TravelY,
			DragBox.Width(), DragBox.Height(), DragScreen.X, DragScreen.Y, InMouseEvent.IsShiftDown());
		return FIntRect(FIntPoint(Corner.X, Corner.Y), FIntPoint(Corner.X, Corner.Y) + DragBox.Size());
	}
	const auto ToCore = [](const TOptional<int32>& Value)
	{
		return Value ? std::optional<int32_t>(*Value) : std::nullopt;
	};
	AcCore::FUiWindowLimits CoreLimits;
	CoreLimits.MinWidth = ToCore(Limits.MinWidth);
	CoreLimits.MaxWidth = ToCore(Limits.MaxWidth);
	CoreLimits.MinHeight = ToCore(Limits.MinHeight);
	CoreLimits.MaxHeight = ToCore(Limits.MaxHeight);
	const AcCore::FUiRect Box = AcCore::ResizeUiWindow({DragBox.Min.X, DragBox.Min.Y, DragBox.Max.X, DragBox.Max.Y},
		static_cast<AcCore::EUiWindowEdge>(DragEdge), TravelX, TravelY, CoreLimits, DragScreen.X, DragScreen.Y,
		InMouseEvent.IsShiftDown());
	return FIntRect(Box.Left, Box.Top, Box.Right, Box.Bottom);
}

int32 AcFindRetailWindowBarAt(const TArray<FAcRetailWindowBar>& Bars, const FIntPoint& Pixel)
{
	return Bars.IndexOfByPredicate([&Pixel](const FAcRetailWindowBar& Bar)
	{
		return Bar.bVisible && Bar.Box.Contains(Pixel);
	});
}

const FAcRetailWindowBar* UAcRetailWindowControls::FindBarAt(const FVector2D& ScreenPointer) const
{
	// The retail pixel under the pointer, not Slate's geometry test, which takes a handle's right and bottom edges too:
	// on the pixel where a drag bar meets a corner, the first of them in the list won (#7028).
	const FIntPoint Pixel = AcRetailPointer::ToWindowPixel(GetCachedGeometry().AbsoluteToLocal(ScreenPointer),
		UWidgetLayoutLibrary::GetViewportScale(this));
	const int32 OnBar = AcFindRetailWindowBarAt(HandleBars, Pixel);
	const bool bShown = Handles.IsValidIndex(OnBar) && Handles[OnBar] && Handles[OnBar]->IsVisible();
	return bShown ? &HandleBars[OnBar] : nullptr;
}

void UAcRetailWindowControls::UpdateCursorRole(uint32 Role)
{
	if (Role == CursorRole || CursorOwner.IsNone())
	{
		return;
	}
	UGameInstance* GameInstance = GetGameInstance();
	if (UMattekarCursorSubsystem* CursorSubsystem =
		GameInstance ? GameInstance->GetSubsystem<UMattekarCursorSubsystem>() : nullptr)
	{
		CursorRole = Role;
		if (Role == AC_CURSOR_ROLE_UNKNOWN)
		{
			CursorSubsystem->ClearRoleLease(CursorOwner);
		}
		else
		{
			CursorSubsystem->SetRoleLease(CursorOwner, Role, 700, EMattekarCursorLeaseScope::NativeOriginal);
		}
	}
}

FReply UAcRetailWindowControls::NativeOnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	// UIElement_Dragbar and UIElement_ResizeBar: a left press on a bar starts the window's move or resize.
	const FVector2D Pointer = InMouseEvent.GetScreenSpacePosition();
	const FAcRetailWindowBar* Bar = FindBarAt(Pointer);
	if (Host && Bar && InMouseEvent.GetEffectingButton() == EKeys::LeftMouseButton &&
		Host->FindWindowBox(ElementId, DragBox))
	{
		bDragging = true;
		DragEdge = Bar->Edge;
		UpdateCursorRole(RetailWindowBarCursor(DragEdge));
		DragStart = Pointer;
		DragScreen = Host->GetScreenSize();
		return FReply::Handled().CaptureMouse(TakeWidget());
	}
	return Super::NativeOnMouseButtonDown(InGeometry, InMouseEvent);
}

FReply UAcRetailWindowControls::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (Host && bDragging)
	{
		Host->PreviewWindowBox(ElementId, DraggedBox(InMouseEvent));
		return FReply::Handled();
	}
	const FAcRetailWindowBar* Bar = FindBarAt(InMouseEvent.GetScreenSpacePosition());
	UpdateCursorRole(Bar ? RetailWindowBarCursor(Bar->Edge) : AC_CURSOR_ROLE_UNKNOWN);
	return Super::NativeOnMouseMove(InGeometry, InMouseEvent);
}

FReply UAcRetailWindowControls::NativeOnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	if (!bDragging || InMouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return Super::NativeOnMouseButtonUp(InGeometry, InMouseEvent);
	}
	bDragging = false;
	if (Host)
	{
		const FIntRect Box = DraggedBox(InMouseEvent);
		if (DragEdge == static_cast<uint32>(AcCore::EUiWindowEdge::Move))
		{
			Host->MoveWindow(ElementId, Box.Min);
		}
		else
		{
			Host->ResizeWindow(ElementId, Box);
		}
	}
	const FAcRetailWindowBar* Bar = FindBarAt(InMouseEvent.GetScreenSpacePosition());
	UpdateCursorRole(Bar ? RetailWindowBarCursor(Bar->Edge) : AC_CURSOR_ROLE_UNKNOWN);
	return FReply::Handled().ReleaseMouseCapture();
}

void UAcRetailWindowControls::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	if (!bDragging)
	{
		UpdateCursorRole(AC_CURSOR_ROLE_UNKNOWN);
	}
	Super::NativeOnMouseLeave(InMouseEvent);
}

void UAcRetailWindowControls::NativeOnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	if (bDragging)
	{
		bDragging = false;
		UpdateCursorRole(AC_CURSOR_ROLE_UNKNOWN);
		if (Host)
		{
			Host->CancelWindowMove(ElementId);
		}
	}
	Super::NativeOnMouseCaptureLost(CaptureLostEvent);
}

void UAcRetailWindowControls::NativeDestruct()
{
	UpdateCursorRole(AC_CURSOR_ROLE_UNKNOWN);
	for (const TObjectPtr<UBorder>& Handle : Handles)
	{
		if (Handle)
		{
			ShowHandle(*Handle, false);
		}
	}
	Super::NativeDestruct();
}
