#pragma once

#include "CoreMinimal.h"

class SWidget;

namespace AcHudPanelViewport
{
	/**
	 * Restack the viewport host that holds HostedWidget by ZOrderDelta, in place.
	 *
	 * UGameViewportSubsystem hosts each added widget in its own SConstraintCanvas on the game
	 * viewport's SOverlay, at the widget's z-order plus an engine offset, and never updates
	 * that overlay slot afterwards: SetWidgetSlot only sets the z-order of the canvas's single
	 * inner slot. Removing and re-adding the widget instead destroys its SObjectWidget, which
	 * runs NativeDestruct and drops a panel's layout roots and owner bindings.
	 *
	 * Returns false, touching nothing, when HostedWidget is not hosted that way: not yet on
	 * the overlay (mid-add) or hosted by something an engine change introduced.
	 */
	bool RestackViewportHost(const TSharedPtr<SWidget>& HostedWidget, int32 ZOrderDelta);
}
