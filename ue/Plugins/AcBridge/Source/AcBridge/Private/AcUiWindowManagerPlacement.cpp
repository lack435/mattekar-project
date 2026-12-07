#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcHudPanel.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManagerPlacementInternal.h"
#include "Kit/AcUiWindowFrame.h"

// ADR 0046 section 4: a window with no saved placement opens in the window zone, the centre band
// between the HUD columns, cascading from the windows already open (against their actual tops, so
// no title bar is covered). The placement is a live anchor on the panel only; the layout profile
// is written only by the player's own drag. The grid's constants are in
// AcUiWindowManagerPlacementInternal.h, shared with docking.

/**
 * One axis of a placement: Desired (the frame's near edge), kept in [ZoneMin, ZoneMax] when the
 * frame fits there, else inside the viewport's margins, else where the canvas re-anchor puts a frame
 * that does not fit the viewport (AcUiOversizedNearEdge: its top on the viewport's, centred across).
 */
static double AcUiPlaceAxis(double ZoneMin, double ZoneMax, double ViewportExtent, double Extent, double Desired,
	EAxis::Type Axis)
{
	if (Extent >= ViewportExtent)
	{
		return AcUiOversizedNearEdge(ViewportExtent, Extent, Axis);
	}
	double Min = ZoneMin;
	double Max = ZoneMax - Extent;
	if (Extent > ZoneMax - ZoneMin)
	{
		Min = FMath::Min(GAcUiZoneMargin, (ViewportExtent - Extent) * 0.5);
		Max = ViewportExtent - Extent - Min;
	}
	return FMath::Clamp(Desired, Min, Max);
}

FAcUiHudZoneOptions UAcUiWindowManager::FindHudZoneOptions(const UWorld* World)
{
	const UAcUiWindowManager* WindowManager = World != nullptr ? Get(World) : nullptr;
	return WindowManager != nullptr ? WindowManager->GetHudZoneOptions() : FAcUiHudZoneOptions();
}

FBox2D UAcUiWindowManager::GetDefaultWindowZone(const FVector2D& ViewportUnits)
{
	// The HUD zones own it (ADR 0046 P4), so the window band and the HUD's places cannot drift.
	return AcUiHudZones::ComputeWindowZone(ViewportUnits);
}

FVector2D UAcUiWindowManager::ComputeDefaultWindowTopLeft(const FVector2D& ViewportUnits,
	const FVector2D& FrameSize, int32 CascadeIndex)
{
	return ComputeCascadeTopLeft(ViewportUnits, FrameSize, CascadeIndex, TConstArrayView<FBox2D>());
}

FVector2D UAcUiWindowManager::ComputeCascadeTopLeft(const FVector2D& ViewportUnits, const FVector2D& FrameSize,
	int32 CascadeIndex, TConstArrayView<FBox2D> Earlier)
{
	const FBox2D Zone = GetDefaultWindowZone(ViewportUnits);
	const double Offset = GAcUiCascadeStep * (FMath::Max(0, CascadeIndex) % GAcUiCascadeSteps);
	// Down: every window's top edge starts on the zone's top, and a step below every earlier
	// window's actual top, so the cascade steps the title bars down one by one whatever the
	// windows' sizes (a larger window opened later never covers an earlier one's title bar).
	double DesiredTop = Zone.Min.Y + Offset;
	for (const FBox2D& Window : Earlier)
	{
		DesiredTop = FMath::Max(DesiredTop, Window.Min.Y + GAcUiCascadeStep);
	}
	const double Top = AcUiPlaceAxis(Zone.Min.Y, Zone.Max.Y, ViewportUnits.Y, FrameSize.Y, DesiredTop, EAxis::Y);
	// Across: centred in the zone, a step right per step.
	double Left = AcUiPlaceAxis(Zone.Min.X, Zone.Max.X, ViewportUnits.X, FrameSize.X,
		(Zone.Min.X + Zone.Max.X - FrameSize.X) * 0.5 + Offset, EAxis::X);
	// Where the viewport has no room for the step down (a frame taller than the zone, as at UI
	// Scale 1.25 on 16:9), the step goes right instead: past the left end of every earlier title
	// bar this window's top would cover, leaving the zone for the viewport's margins if it must,
	// so each of those title bars keeps a step of itself in view.
	double Need = -TNumericLimits<double>::Max();
	for (const FBox2D& Window : Earlier)
	{
		if (Top + 0.01 < Window.Min.Y + GAcUiCascadeStep)
		{
			Need = FMath::Max(Need, Window.Min.X + GAcUiCascadeStep);
		}
	}
	if (Left < Need && FrameSize.X < ViewportUnits.X)
	{
		const double Margin = FMath::Min(GAcUiZoneMargin, (ViewportUnits.X - FrameSize.X) * 0.5);
		Left = FMath::Max(Left, FMath::Min(Need, ViewportUnits.X - FrameSize.X - Margin));
	}
	return FVector2D(Left, Top);
}

bool UAcUiWindowManager::ComputeHostTitleBarClearTopLeft(const FVector2D& ViewportUnits, const FBox2D& Host,
	const FBox2D& Guest, FVector2D& OutTopLeft)
{
	// The title bar's start: its first step across and a step down, where a drag takes the host.
	const FBox2D TitleStart(Host.Min, Host.Min + FVector2D(GAcUiCascadeStep, GAcUiCascadeStep));
	const bool bCovers = Guest.Min.X < TitleStart.Max.X - 0.01 && Guest.Max.X > TitleStart.Min.X + 0.01 &&
		Guest.Min.Y < TitleStart.Max.Y - 0.01 && Guest.Max.Y > TitleStart.Min.Y + 0.01;
	if (!bCovers)
	{
		return false;
	}
	const FVector2D Size = Guest.GetSize();
	// Down: its top a step below the host's, as the cascade steps title bars down.
	if (TitleStart.Max.Y + Size.Y <= ViewportUnits.Y + 0.01)
	{
		OutTopLeft = FVector2D(Guest.Min.X, TitleStart.Max.Y);
		return true;
	}
	// No room below: a step right of the title bar's left end, as the cascade goes right when it must.
	if (TitleStart.Max.X + Size.X <= ViewportUnits.X + 0.01)
	{
		OutTopLeft = FVector2D(TitleStart.Max.X, Guest.Min.Y);
		return true;
	}
	return false;
}

FVector2D UAcUiWindowManager::ComputeWindowCascadeTopLeft(const UAcHudPanel& Panel, const FVector2D& ViewportUnits,
	const FVector2D& FrameSize, int32 CascadeIndex) const
{
	// The open windows at a default placement on an earlier step of this round of the cascade,
	// each placed as it was (against the ones before it), so the answer does not depend on which
	// window resolves first after a viewport change.
	struct FEarlierWindow
	{
		int32 Step = INDEX_NONE;
		FVector2D Size = FVector2D::ZeroVector;
		FBox2D Rect = FBox2D(ForceInit);
	};
	const int32 Step = FMath::Max(0, CascadeIndex);
	const int32 RoundStart = Step - Step % GAcUiCascadeSteps;
	TArray<FEarlierWindow> Windows;
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : WindowStack)
	{
		const UAcHudPanel* Other = Entry.Get();
		const int32 OtherStep = Other != nullptr ? Other->GetDefaultPlacementStep() : INDEX_NONE;
		if (Other == nullptr || Other == &Panel || !Other->IsInViewport() || !Other->IsVisible() ||
			OtherStep == INDEX_NONE || OtherStep < RoundStart || OtherStep >= Step)
		{
			continue;
		}
		// The size it was placed at; one still waiting for its first placement, its frame's now.
		FVector2D Size = Other->DefaultPlacementSize;
		if ((Size.X <= 1.0 || Size.Y <= 1.0) && Other->HudLayoutRoot != nullptr)
		{
			Size = FVector2D(Other->HudLayoutRoot->GetDesiredSize());
		}
		if (Size.X > 1.0 && Size.Y > 1.0)
		{
			Windows.Add(FEarlierWindow{OtherStep, Size});
		}
	}
	Windows.StableSort([](const FEarlierWindow& A, const FEarlierWindow& B) { return A.Step < B.Step; });
	TArray<FBox2D> Earlier;
	for (int32 Index = 0; Index < Windows.Num(); ++Index)
	{
		Earlier.Reset();
		for (int32 Prior = 0; Prior < Index; ++Prior)
		{
			if (Windows[Prior].Step < Windows[Index].Step)
			{
				Earlier.Add(Windows[Prior].Rect);
			}
		}
		const FVector2D TopLeft = ComputeCascadeTopLeft(ViewportUnits, Windows[Index].Size, Windows[Index].Step, Earlier);
		Windows[Index].Rect = FBox2D(TopLeft, TopLeft + Windows[Index].Size);
	}
	Earlier.Reset();
	for (const FEarlierWindow& Window : Windows)
	{
		Earlier.Add(Window.Rect);
	}
	return ComputeCascadeTopLeft(ViewportUnits, FrameSize, Step, Earlier);
}

bool UAcUiWindowManager::IsCascadeStepHeld(int32 Step, const UAcHudPanel* Except) const
{
	return WindowStack.ContainsByPredicate([this, Step, Except](const TWeakObjectPtr<UAcHudPanel>& Entry)
	{
		const UAcHudPanel* Panel = Entry.Get();
		return Panel != nullptr && Panel != Except && Panel->IsInViewport() && Panel->IsVisible() &&
			GetHeldCascadeStep(*Panel) == Step;
	});
}

int32 UAcUiWindowManager::GetHeldCascadeStep(const UAcHudPanel& Panel) const
{
	// A docked Inventory holds the step its group is centred on (ADR 0046 P3), which may differ
	// from a default step it opened with until its tick replaces that placement.
	const int32 Home = FindDockHomeStep(Panel);
	return Home != INDEX_NONE ? Home : Panel.GetDefaultPlacementStep();
}

int32 UAcUiWindowManager::FindFreeCascadeStep(const UAcHudPanel* Except) const
{
	TSet<int32> Held;
	CollectHeldCascadeSteps(Held, [Except](const UAcHudPanel& Panel) { return &Panel == Except; });
	return NextFreeCascadeStep(Held);
}

void UAcUiWindowManager::CollectHeldCascadeSteps(TSet<int32>& OutHeld, TFunctionRef<bool(const UAcHudPanel&)> Skip) const
{
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : WindowStack)
	{
		// Open windows only, as IsCascadeStepHeld: one taken off the viewport without a visibility
		// event stays in the stack until the next pre-tick prunes it, and holds nothing.
		const UAcHudPanel* Panel = Entry.Get();
		if (Panel == nullptr || !Panel->IsInViewport() || !Panel->IsVisible() || Skip(*Panel))
		{
			continue;
		}
		const int32 Step = GetHeldCascadeStep(*Panel);
		if (Step != INDEX_NONE)
		{
			OutHeld.Add(Step);
		}
	}
}

int32 UAcUiWindowManager::NextFreeCascadeStep(const TSet<int32>& Held)
{
	// The step after the lowest window's: a new window opens below every open window's title
	// bar, so it never covers one (the raise puts it on top). Past the end of the cascade, the
	// first step no open window holds; with all eight held, round again.
	int32 Highest = INDEX_NONE;
	for (const int32 Step : Held)
	{
		Highest = FMath::Max(Highest, Step);
	}
	if (Highest + 1 < GAcUiCascadeSteps)
	{
		return Highest + 1;
	}
	for (int32 Step = 0; Step < GAcUiCascadeSteps; ++Step)
	{
		if (!Held.Contains(Step))
		{
			return Step;
		}
	}
	return Highest + 1;
}

void UAcUiWindowManager::PlaceWindowIfUnplaced(UAcHudPanel& Panel, int32 CascadeIndex)
{
	const FName Id = Panel.GetHudPanelId();
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
	// A framed mod window has no descriptor and is placed like any window.
	const EAcUiZone Zone = Descriptor != nullptr ? Descriptor->DefaultZone
		: Panel.GetWindowFrame() != nullptr ? EAcUiZone::WindowBand : EAcUiZone::None;
	if (Zone != EAcUiZone::WindowBand)
	{
		return;
	}
	if (Panel.HasSessionPlacement())
	{
		// A reopened window keeps this session's place, unless it is still at its default
		// placement on a step another open window took while it was closed: it would open right
		// over that window, so it is placed again, below the open ones.
		const int32 Step = Panel.PendingPlacementCascade == INDEX_NONE ? Panel.DefaultPlacementCascade : INDEX_NONE;
		if (Step == INDEX_NONE || !IsCascadeStepHeld(Step, &Panel))
		{
			return;
		}
		UE_LOG(LogAcUi, Verbose, TEXT("Window %s: its cascade step %d is held by another open window; placed again"),
			*Id.ToString(), Step);
	}
	// A saved placement (the character's, or the account default it follows) always wins.
	const FAcLayoutEntry* Entry = LayoutProfiles.IsActive() ? LayoutProfiles.Find(Id) : nullptr;
	if (Entry != nullptr && Entry->bHasAnchor)
	{
		return;
	}
	Panel.RequestDefaultPlacement(CascadeIndex);
	UE_LOG(LogAcUi, Verbose, TEXT("Window %s takes the default placement (cascade step %d)"),
		*Id.ToString(), CascadeIndex);
}
