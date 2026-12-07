#include "AcHudPanelViewport.h"

#include "AcBridgeLog.h"
#include "AcHudPanel.h"
#include "Blueprint/GameViewportSubsystem.h"
#include "Layout/Children.h"
#include "Widgets/SOverlay.h"

bool AcHudPanelViewport::RestackViewportHost(
	const TSharedPtr<SWidget>& HostedWidget, int32 ZOrderDelta)
{
	static const FName HostType(TEXT("SConstraintCanvas"));
	static const FName LayerType(TEXT("SOverlay"));
	const TSharedPtr<SWidget> Host =
		HostedWidget.IsValid() ? HostedWidget->GetParentWidget() : nullptr;
	const TSharedPtr<SWidget> Layer = Host.IsValid() ? Host->GetParentWidget() : nullptr;
	if (!Layer.IsValid() || Host->GetType() != HostType || Layer->GetType() != LayerType)
	{
		return false;
	}
	FChildren* Children = Layer->GetChildren();
	for (int32 Index = 0; Index < Children->Num(); ++Index)
	{
		if (&Children->GetChildAt(Index).Get() == Host.Get())
		{
			// An SOverlay's children are all FOverlaySlots, but FChildren only hands out const
			// slots. SetZOrder moves the slot above its equal-z peers, as a fresh add would.
			SOverlay::FOverlaySlot& Slot = const_cast<SOverlay::FOverlaySlot&>(
				static_cast<const SOverlay::FOverlaySlot&>(Children->GetSlotAt(Index)));
			Slot.SetZOrder(Slot.GetZOrder() + ZOrderDelta);
			return true;
		}
	}
	return false;
}

void UAcHudPanel::ApplyHudViewportZOrder(bool bUnlocked)
{
	if (NormalViewportZOrder == INDEX_NONE || LayoutEditViewportZOrder == INDEX_NONE)
	{
		return;
	}
	const int32 DesiredZOrder = bUnlocked ? LayoutEditViewportZOrder : NormalViewportZOrder;
	UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
	if (AppliedViewportZOrder == DesiredZOrder || Viewport == nullptr)
	{
		return;
	}
	FGameViewportWidgetSlot ViewportSlot = Viewport->GetWidgetSlot(this);
	const int32 HostedZOrder = ViewportSlot.ZOrder;
	ViewportSlot.ZOrder = DesiredZOrder;
	if (!Viewport->IsWidgetAdded(this))
	{
		// Nothing is hosted yet; the slot is kept for the panel's own AddToViewport.
		Viewport->SetWidgetSlot(this, ViewportSlot);
	}
	else if (HostedZOrder != DesiredZOrder)
	{
		// Never remove and re-add the panel to restack it: that destroys its Slate widget
		// (see AcHudPanelViewport.h), so a window raised in the middle of a press or drag
		// would lose it. The window manager's restacks all come through here.
		if (!AcHudPanelViewport::RestackViewportHost(
			GetCachedWidget(), DesiredZOrder - HostedZOrder))
		{
			static bool bWarned = false;
			UE_CLOG(!bWarned, LogAcUi, Warning,
				TEXT("HUD panel %s: viewport host is not a constraint canvas on the viewport ")
				TEXT("overlay, so it stays at z-order %d instead of %d (retried each tick)"),
				*GetHudPanelId().ToString(), HostedZOrder, DesiredZOrder);
			bWarned = true;
			return;
		}
		Viewport->SetWidgetSlot(this, ViewportSlot);
	}
	AppliedViewportZOrder = DesiredZOrder;
}
