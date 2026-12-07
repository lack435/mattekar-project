#include "AcHudPanel.h"

#include "AcEditHudDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcUiHudZones.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManagerPlacementInternal.h"

#include "Components/CanvasPanelSlot.h"
#include "Components/PanelWidget.h"
#include "Slate/WidgetTransform.h"

// ADR 0046 P5-3 (#2304): a HUD element's look -- shown or hidden, scale, opacity -- from its layout-profile entry,
// applied on its frame (HudLayoutRoot), never on the panel, so it never fights the panel's own visibility (a
// domain showing or hiding its element). The store keeps the values as read; this applies them clamped.

/** A hidden element's placeholder in Edit HUD: faint, so it can be found and shown again. */
static constexpr float GAcHiddenElementPlaceholderOpacity = 0.35f;

bool UAcEditHudDomain::CanHideElementId(FName Id)
{
	// The user's Q8(a) on #2304: every HUD element but Chat (and its tab windows). Notifications and the world
	// tooltip (and the fellowship invitation, #2414, and the server's dialogs, #2902) take no HUD layout and keep their own settings; the toolbar
	// is Edit HUD itself.
	const FString Key = Id.ToString();
	return !Id.IsNone() && Id != AcUiPanels::EditHudPanelId && Id != TEXT("Notifications") && Id != TEXT("WorldTooltip") &&
		Id != TEXT("FellowshipInvite") && Id != TEXT("AllegianceRequest") && Id != TEXT("ServerDialog") &&
		!Key.Equals(AcLayoutProfileFormat::ChatPanelKey, ESearchCase::IgnoreCase) &&
		!Key.StartsWith(FString(AcLayoutProfileFormat::ChatPanelKey) + TEXT("."), ESearchCase::IgnoreCase);
}

bool UAcHudPanel::TakesElementAppearance() const
{
	return TakesHudLayout() && !IsLayoutInteractionAlwaysEnabled() && GetHudPanelId() != AcUiPanels::EditHudPanelId;
}

bool UAcHudPanel::CanHideElement() const
{
	return TakesElementAppearance() && UAcEditHudDomain::CanHideElementId(GetHudPanelId());
}

bool UAcHudPanel::CanScaleElement() const
{
	return TakesElementAppearance() && (!HudResizableRoot || KeepsScaleWithResize());
}

double UAcHudPanel::GetElementScale() const
{
	return CanScaleElement() ? AcLayoutProfileFormat::ClampElementScale(ElementScale) : 1.0;
}

double UAcHudPanel::GetElementOpacity() const
{
	return TakesElementAppearance() ? AcLayoutProfileFormat::ClampElementOpacity(ElementOpacity) : 1.0;
}

bool UAcHudPanel::IsElementCollapsed() const
{
	return IsElementHidden() && !UAcEditHudDomain::IsEditingIn(GetWorld());
}

void UAcHudPanel::ApplyElementAppearance(const FVector2D& CanvasSize)
{
	if (!HudLayoutRoot)
	{
		return;
	}
	// Hidden: the frame collapses (and so drops its pointer blockers: UpdateHudPointerBlockers), except in Edit
	// HUD, where it is a faint placeholder the player can still drag and show again.
	const bool bCollapse = IsElementCollapsed();
	if (bCollapse != bElementFrameCollapsed)
	{
		if (bCollapse)
		{
			CancelLayoutDrag();
			ElementRestoreVisibility = HudLayoutRoot->GetVisibility();
			HudLayoutRoot->SetVisibility(ESlateVisibility::Collapsed);
		}
		else
		{
			HudLayoutRoot->SetVisibility(ElementRestoreVisibility);
		}
		bElementFrameCollapsed = bCollapse;
	}
	// Opacity over everything the frame draws, so a panel fill ends at ac.Ui.PanelOpacity times it.
	const float Opacity = IsElementHidden() ? GAcHiddenElementPlaceholderOpacity : static_cast<float>(GetElementOpacity());
	if (!FMath::IsNearlyEqual(Opacity, AppliedElementOpacity, 0.001f))
	{
		HudLayoutRoot->SetRenderOpacity(Opacity);
		AppliedElementOpacity = Opacity;
	}
	// Scale about the slot's alignment point: a placed element (a centre anchor) about its centre, a zoned one
	// away from its zone's corner; then moved the least that keeps it on the canvas.
	const double Scale = GetElementScale();
	FVector2D Pivot(0.5, 0.5);
	FVector2D Translation = FVector2D::ZeroVector;
	const UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot);
	if (!FMath::IsNearlyEqual(Scale, 1.0) && CanvasSlot && AcUiHudZones::IsZonePlaceable(CanvasSlot->GetAnchors()))
	{
		Pivot = CanvasSlot->GetAlignment();
		FVector2D ParentSize = HudLayoutRoot->GetParent()
			? FVector2D(HudLayoutRoot->GetParent()->GetCachedGeometry().GetLocalSize()) : FVector2D::ZeroVector;
		if (ParentSize.X <= 1.0 || ParentSize.Y <= 1.0)
		{
			ParentSize = CanvasSize;
		}
		const FVector2D Desired = FVector2D(HudLayoutRoot->GetDesiredSize());
		if (ParentSize.X > 1.0 && ParentSize.Y > 1.0 && Desired.X > 1.0 && Desired.Y > 1.0)
		{
			const FBox2D Layout = AcUiLayoutCheck::ArrangeCanvasSlot(CanvasSlot->GetAnchors(), CanvasSlot->GetOffsets(),
				CanvasSlot->GetAlignment(), CanvasSlot->GetAutoSize(), Desired, ParentSize);
			Translation = AcUiKeepOnViewportShift(AcUiScaleAboutAlignment(Layout, Pivot, Scale), ParentSize);
		}
	}
	if (FMath::IsNearlyEqual(Scale, AppliedElementScale) && Pivot.Equals(AppliedElementPivot, 0.0001) &&
		Translation.Equals(AppliedElementTranslation, 0.01))
	{
		return;
	}
	AppliedElementScale = Scale;
	AppliedElementPivot = Pivot;
	AppliedElementTranslation = Translation;
	HudLayoutRoot->SetRenderTransformPivot(Pivot);
	HudLayoutRoot->SetRenderTransform(FWidgetTransform(Translation, FVector2D(Scale, Scale), FVector2D::ZeroVector, 0.0f));
}
