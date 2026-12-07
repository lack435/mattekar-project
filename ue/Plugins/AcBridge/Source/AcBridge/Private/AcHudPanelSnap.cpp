#include "AcHudPanel.h"

#include "AcEditHudDomain.h"
#include "AcUiHudSnap.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"

#include "Components/CanvasPanelSlot.h"
#include "Components/PanelWidget.h"
#include "GenericPlatform/GenericApplication.h"

// ADR 0046 section 5 (P5-2, #2304): Edit HUD's snapping on the panel side. The rules themselves are
// AcUiHudSnap's; here a HUD element finds the frames it snaps to, and a drop on its home zone returns it there.

bool UAcHudPanel::IsSnapBypassHeld(const FModifierKeysState& Modifiers)
{
	return Modifiers.IsAltDown();
}

bool UAcHudPanel::IsEditHudSnapping() const
{
	// A window (framed, contextual or a mod's) moves freely, as does a dock guest: only HUD elements snap.
	return !IsLayoutInteractionAlwaysEnabled() && !UAcUiWindowManager::IsDockGuest(GetHudPanelId()) &&
		UAcEditHudDomain::IsEditingIn(GetWorld());
}

bool UAcHudPanel::GetEditHudFrame(FBox2D& OutFrame) const
{
	OutFrame = FBox2D(ForceInit);
	if (IsLayoutInteractionAlwaysEnabled() || GetHudPanelId() == AcUiPanels::EditHudPanelId ||
		!HudLayoutRoot || !HudLayoutRoot->IsVisible() || !IsEffectivelyShown() || IsElementHidden())
	{
		return false;
	}
	return GetFrameCanvasRect(OutFrame);
}

void UAcHudPanel::ResolveLayoutDragTopLeft(const FVector2D& DesiredTopLeft, const FVector2D& CanvasSize,
	const FVector2D& FrameSize, bool bBypassSnap, FAcUiHudSnapResult& OutSnap) const
{
	const bool bSnap = !bBypassSnap && IsEditHudSnapping();
	TArray<FAcUiHudSnapFrame> Neighbours;
	UWorld* World = GetWorld();
	if (bSnap && World != nullptr)
	{
		const FName Self = GetHudPanelId();
		AcUiPanels::ForEachLivePanel(*World, [&Neighbours, Self](UAcHudPanel& Panel)
		{
			FAcUiHudSnapFrame Frame;
			Frame.Id = Panel.GetHudPanelId();
			if (Frame.Id != Self && Panel.GetEditHudFrame(Frame.Rect))
			{
				Neighbours.Add(Frame);
			}
		});
	}
	// The player's grid size (#2316, a machine setting the Edit HUD toolbar sets; Off still snaps to edges).
	const UAcEditHudDomain* EditHud = World != nullptr ? UAcEditHudDomain::FindEditing(World) : nullptr;
	const double Grid = EditHud != nullptr ? static_cast<double>(EditHud->GetGridSize()) : AcUiHudSnap::GDefaultGrid;
	// Without snapping, only the canvas clamp: the frame's top-left stays inside it.
	OutSnap = AcUiHudSnap::Snap(GetHudPanelId(), DesiredTopLeft, FrameSize, CanvasSize, Neighbours, !bSnap, Grid,
		GetHudZoneOptions());
}

void UAcHudPanel::ReturnToHomeZone()
{
	// The authored slot (never the resizable size: Chat keeps its own), then the zone's place for this canvas.
	UCanvasPanelSlot* CanvasSlot = HudLayoutRoot != nullptr ? Cast<UCanvasPanelSlot>(HudLayoutRoot->Slot) : nullptr;
	if (CanvasSlot != nullptr && bCapturedDefaultLayout)
	{
		CanvasSlot->SetAnchors(DefaultAnchors);
		CanvasSlot->SetOffsets(DefaultOffsets);
		CanvasSlot->SetAlignment(DefaultAlignment);
		CanvasSlot->SetAutoSize(bDefaultAutoSize);
	}
	bHasSavedLayoutAnchor = false;
	bHasProfileLayoutAnchor = false;
	DefaultPlacementCascade = INDEX_NONE;
	PlacementOrigin = EAcHudPlacementOrigin::Authored;
	const FVector2D CanvasSize = HudLayoutRoot != nullptr && HudLayoutRoot->GetParent() != nullptr
		? FVector2D(HudLayoutRoot->GetParent()->GetCachedGeometry().GetLocalSize()) : FVector2D::ZeroVector;
	ApplyHudZoneDefault(CanvasSize);
	UAcUiWindowManager* WindowManager = PresentingWindowManager.IsValid()
		? PresentingWindowManager.Get() : UAcUiWindowManager::Get(GetWorld());
	if (WindowManager != nullptr)
	{
		WindowManager->RecordPanelHome(GetHudPanelId());
	}
}
