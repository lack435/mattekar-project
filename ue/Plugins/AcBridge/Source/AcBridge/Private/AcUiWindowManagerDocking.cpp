#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcUiLayoutCheck.h"
#include "AcUiPanelRegistry.h"
#include "AcUiWindowManagerPlacementInternal.h"

// ADR 0046 P3 docking, pure: where a contextual window docks beside its host (the Inventory), and
// the host's open and close bookkeeping. Nothing here touches a widget or the layout profile; the
// window manager applies the results (AcUiWindowManagerDockingRuntime.cpp). A host the player placed
// is never moved or resized, not even for the session.

namespace AcUiWindowDocking
{
	/** One candidate of the ladder: a guest (its index in the inputs) on an edge, at a rung. */
	struct FPlacement
	{
		int32 Guest = INDEX_NONE;
		EAcUiDockEdge Edge = EAcUiDockEdge::None;
		EAcUiDockRung Rung = EAcUiDockRung::None;
	};

	using FRungs = TArray<EAcUiDockRung, TInlineAllocator<4>>;

	static const TCHAR* EdgeName(EAcUiDockEdge Edge)
	{
		switch (Edge)
		{
		case EAcUiDockEdge::Left: return TEXT("Left");
		case EAcUiDockEdge::Below: return TEXT("Below");
		case EAcUiDockEdge::None: break;
		}
		return TEXT("None");
	}

	/** The rungs Guest tries on Edge, in order. */
	static FRungs GetRungs(EAcUiDockEdge Edge, const FAcUiDockGuestInput& Guest, bool bHostFixed)
	{
		FRungs Rungs;
		if (Edge == EAcUiDockEdge::Left)
		{
			Rungs = {EAcUiDockRung::Defaults, EAcUiDockRung::GuestShrunk, EAcUiDockRung::OverPlayerColumn};
			// The loot tray never covers the target frame. Beside a saved host the last rung would
			// give no more room than the one before: the host does not move, so only the band's left
			// end matters, and both spills end at the viewport's margin.
			if (!Guest.bCombatContext && !bHostFixed)
			{
				Rungs.Add(EAcUiDockRung::OverBothColumns);
			}
		}
		else if (Edge == EAcUiDockEdge::Below)
		{
			Rungs = {EAcUiDockRung::Defaults, EAcUiDockRung::GuestShrunk};
			// Only a host the player has not placed shrinks for a guest below it: a saved host keeps
			// its size, and the guest goes to its next edge instead.
			if (!bHostFixed)
			{
				Rungs.Add(EAcUiDockRung::HostShrunk);
			}
		}
		return Rungs;
	}

	/**
	 * One extent of a guest in Room: its own when bOwnOnly (which must fit), else its own where it
	 * fits and otherwise all of Room, down to its minimum. False when it does not fit.
	 */
	static bool FitExtent(double Own, double Minimum, double Room, bool bOwnOnly, double& OutExtent)
	{
		if (bOwnOnly)
		{
			OutExtent = Own;
			return Own <= Room + GAcUiDockFitTolerance;
		}
		OutExtent = FMath::Max(FMath::Min(Own, Room), Minimum);
		return Room >= Minimum - GAcUiDockFitTolerance;
	}

	/**
	 * Lay out Placements (at most one per edge) into Out, which has an entry per guest; false when
	 * any of them breaks a rule, earlier guests' included.
	 */
	static bool Solve(const FAcUiDockInputs& Inputs, TConstArrayView<FPlacement> Placements, FAcUiDockedLayout& Out)
	{
		const double Tolerance = GAcUiDockFitTolerance;
		const FBox2D Zone = UAcUiWindowManager::GetDefaultWindowZone(Inputs.ViewportUnits);
		const FPlacement* Left = Placements.FindByPredicate(
			[](const FPlacement& Placement) { return Placement.Edge == EAcUiDockEdge::Left; });
		const FPlacement* Below = Placements.FindByPredicate(
			[](const FPlacement& Placement) { return Placement.Edge == EAcUiDockEdge::Below; });
		const FVector2D Host = Inputs.HostSize;

		// Down: a guest below takes the room under the host as far as the zone's bottom (never over
		// the combat cluster) -- the whole zone's height with a movable host, the rest under a saved
		// one. Only a movable host shrinks (GetRungs), and it moves with its guest within the zone.
		double HostHeight = Host.Y;
		double BelowHeight = 0.0;
		if (Below != nullptr)
		{
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Below->Guest];
			const double Room = Zone.Max.Y - (Inputs.bHostFixed ? Inputs.HostTopLeft.Y : Zone.Min.Y);
			if (Below->Rung == EAcUiDockRung::HostShrunk)
			{
				check(!Inputs.bHostFixed);
				BelowHeight = Guest.MinSize.Y;
				HostHeight = FMath::Min(Host.Y, Room - BelowHeight);
				if (HostHeight < FMath::Max(GAcUiDockHostMinHeight, Inputs.HostMinSize.Y) - Tolerance)
				{
					return false;
				}
			}
			else if (!FitExtent(Guest.Size.Y, Guest.MinSize.Y, Room - Host.Y, Below->Rung == EAcUiDockRung::Defaults,
				BelowHeight))
			{
				return false;
			}
		}

		// Across: the band the pair stays in, the window zone or a spill over the HUD columns.
		double BandMin = Zone.Min.X;
		double BandMax = Zone.Max.X;
		if (Left != nullptr &&
			(Left->Rung == EAcUiDockRung::OverPlayerColumn || Left->Rung == EAcUiDockRung::OverBothColumns))
		{
			BandMin = GAcUiZoneMargin;
			if (Left->Rung == EAcUiDockRung::OverBothColumns)
			{
				BandMax = Inputs.ViewportUnits.X - GAcUiZoneMargin;
			}
		}
		double LeftWidth = 0.0;
		if (Left != nullptr)
		{
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Left->Guest];
			// Beside a saved host, the room from the band's left end to the host; beside a movable
			// one, the band less the host.
			const double Room = Inputs.bHostFixed ? Inputs.HostTopLeft.X - BandMin : BandMax - BandMin - Host.X;
			if (!FitExtent(Guest.Size.X, Guest.MinSize.X, Room, Left->Rung == EAcUiDockRung::Defaults, LeftWidth))
			{
				return false;
			}
		}
		// A guest below never crosses into the awareness column, and under a saved host it may reach
		// the viewport's left margin but not past the host's right edge, so it stays right-aligned
		// (a movable host's group keeps it so: the group is at least as wide as the guest).
		const double BelowMin = Inputs.bHostFixed ? GAcUiZoneMargin : BandMin;
		const double BelowMax = FMath::Min(FMath::Min(BandMax, Zone.Max.X),
			Inputs.bHostFixed ? Inputs.HostTopLeft.X + Host.X : TNumericLimits<double>::Max());
		double BelowWidth = 0.0;
		if (Below != nullptr)
		{
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Below->Guest];
			if (!FitExtent(Guest.Size.X, Guest.MinSize.X, BelowMax - BelowMin, Below->Rung == EAcUiDockRung::Defaults,
				BelowWidth))
			{
				return false;
			}
		}

		FVector2D HostTopLeft = Inputs.HostTopLeft;
		if (!Inputs.bHostFixed)
		{
			// A movable host goes with its guests as one group, centred where the host was and kept
			// in the band, the host at its right end.
			const double GroupWidth = FMath::Max(LeftWidth + Host.X, BelowWidth);
			if (GroupWidth > BandMax - BandMin + Tolerance)
			{
				return false;
			}
			const double Centre = Inputs.HostTopLeft.X + Host.X * 0.5;
			const double GroupLeft = FMath::Max(BandMin, FMath::Min(Centre - GroupWidth * 0.5, BandMax - GroupWidth));
			HostTopLeft.X = GroupLeft + GroupWidth - Host.X;
			if (Below != nullptr)
			{
				const double GroupHeight = HostHeight + BelowHeight;
				HostTopLeft.Y = FMath::Max(Zone.Min.Y, FMath::Min(HostTopLeft.Y, Zone.Max.Y - GroupHeight));
			}
		}
		const FVector2D HostBottomRight(HostTopLeft.X + Host.X, HostTopLeft.Y + HostHeight);
		Out.HostRect = FBox2D(HostTopLeft, HostBottomRight);
		Out.bHostShrunk = HostHeight < Host.Y - Tolerance;
		Out.bHostMoved = !HostTopLeft.Equals(Inputs.HostTopLeft, Tolerance);

		for (const FPlacement& Placement : Placements)
		{
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Placement.Guest];
			FBox2D Rect(ForceInit);
			if (Placement.Edge == EAcUiDockEdge::Left)
			{
				// Tops aligned, and no taller than the host, except as far as its own minimum: the Inventory is as short
				// as a nearly empty pack makes it (#8710), and opening one must not undock the Vendor. Past the host it
				// keeps to the zone, and off a guest below.
				const double Height = FMath::Max(FMath::Min(Guest.Size.Y, HostHeight), Guest.MinSize.Y);
				if (Height > HostHeight + Tolerance && (Below || HostTopLeft.Y + Height > Zone.Max.Y + Tolerance))
				{
					return false;
				}
				Rect = FBox2D(FVector2D(HostTopLeft.X - LeftWidth, HostTopLeft.Y),
					FVector2D(HostTopLeft.X, HostTopLeft.Y + Height));
			}
			else
			{
				// Right edges aligned where the band allows, extending left (under a left guest); it
				// must still sit under the host, and above the combat cluster.
				const double BelowLeft = FMath::Max(BelowMin,
					FMath::Min(HostBottomRight.X - BelowWidth, BelowMax - BelowWidth));
				Rect = FBox2D(FVector2D(BelowLeft, HostBottomRight.Y),
					FVector2D(BelowLeft + BelowWidth, HostBottomRight.Y + BelowHeight));
				if (Rect.Min.X >= HostBottomRight.X - Tolerance || Rect.Max.X <= HostTopLeft.X + Tolerance ||
					Rect.Max.Y > Zone.Max.Y + Tolerance)
				{
					return false;
				}
			}
			FAcUiDockedWindow& Window = Out.Guests[Placement.Guest];
			Window.Edge = Placement.Edge;
			Window.Rung = Placement.Rung;
			Window.Rect = Rect;
			const FVector2D Size = Rect.GetSize();
			Window.bSessionShrunk = Size.X < Guest.Size.X - Tolerance || Size.Y < Guest.Size.Y - Tolerance;
		}
		return true;
	}

	/** An empty layout for Inputs: the host where it was given, every guest undocked. */
	static FAcUiDockedLayout MakeUndockedLayout(const FAcUiDockInputs& Inputs)
	{
		FAcUiDockedLayout Layout;
		Layout.HostRect = FBox2D(Inputs.HostTopLeft, Inputs.HostTopLeft + Inputs.HostSize);
		Layout.Guests.SetNum(Inputs.Guests.Num());
		for (int32 Index = 0; Index < Inputs.Guests.Num(); ++Index)
		{
			Layout.Guests[Index].Id = Inputs.Guests[Index].Id;
		}
		return Layout;
	}
}

bool UAcUiWindowManager::DescribeDockGuest(FName Id, FAcUiDockGuestInput& OutGuest)
{
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
	if (Descriptor == nullptr || Descriptor->DockHost.IsNone() || Descriptor->DockEdges.IsEmpty())
	{
		return false;
	}
	OutGuest.Id = Id;
	OutGuest.Size = Descriptor->DefaultSize;
	OutGuest.MinSize = Descriptor->MinSize.X > 0.0 ? Descriptor->MinSize : Descriptor->DefaultSize;
	OutGuest.Edges = Descriptor->DockEdges;
	OutGuest.bCombatContext = Descriptor->bCombatContext;
	return true;
}

FAcUiDockedLayout UAcUiWindowManager::ComputeDockedLayout(const FAcUiDockInputs& Inputs)
{
	using AcUiWindowDocking::FPlacement;
	const int32 GuestCount = Inputs.Guests.Num();
	FAcUiDockedLayout Layout = AcUiWindowDocking::MakeUndockedLayout(Inputs);
	TArray<FPlacement, TInlineAllocator<4>> Placed;
	TArray<FString, TInlineAllocator<4>> Notes;
	Notes.SetNum(GuestCount);
	TArray<bool, TInlineAllocator<4>> Held;
	Held.Init(false, GuestCount);
	int32 Rounds = 0;
	for (const FAcUiDockGuestInput& Guest : Inputs.Guests)
	{
		Rounds = FMath::Max(Rounds, Guest.Edges.Num());
	}
	// Round by round, each guest not yet docked tries its next edge, in the order the guests opened:
	// every guest's first choice comes before any guest's fallback.
	for (int32 Round = 0; Round < Rounds; ++Round)
	{
		for (int32 Index = 0; Index < GuestCount; ++Index)
		{
			const FAcUiDockGuestInput& Guest = Inputs.Guests[Index];
			const bool bPlaced = Placed.ContainsByPredicate(
				[Index](const FPlacement& Placement) { return Placement.Guest == Index; });
			if (bPlaced || Round >= Guest.Edges.Num())
			{
				continue;
			}
			const EAcUiDockEdge Edge = Guest.Edges[Round];
			FString& Note = Notes[Index];
			if (!Note.IsEmpty())
			{
				Note += TEXT("; ");
			}
			const FPlacement* Holder = Placed.FindByPredicate(
				[Edge](const FPlacement& Placement) { return Placement.Edge == Edge; });
			if (Holder != nullptr)
			{
				Held[Index] = true;
				Note += FString::Printf(TEXT("%s: held by %s"), AcUiWindowDocking::EdgeName(Edge),
					*Inputs.Guests[Holder->Guest].Id.ToString());
				continue;
			}
			bool bDocked = false;
			for (const EAcUiDockRung Rung : AcUiWindowDocking::GetRungs(Edge, Guest, Inputs.bHostFixed))
			{
				Placed.Add(FPlacement{Index, Edge, Rung});
				FAcUiDockedLayout Candidate = AcUiWindowDocking::MakeUndockedLayout(Inputs);
				if (AcUiWindowDocking::Solve(Inputs, Placed, Candidate))
				{
					Layout = MoveTemp(Candidate);
					bDocked = true;
					break;
				}
				Placed.Pop(EAllowShrinking::No);
			}
			if (!bDocked)
			{
				Note += FString::Printf(TEXT("%s: no room"), AcUiWindowDocking::EdgeName(Edge));
			}
		}
	}
	for (int32 Index = 0; Index < GuestCount; ++Index)
	{
		FAcUiDockedWindow& Window = Layout.Guests[Index];
		if (Window.IsDocked())
		{
			continue;
		}
		Window.UndockReason = Held[Index] ? EAcUiUndockReason::EdgeHeld : EAcUiUndockReason::NoRoom;
		Window.UndockNote = Notes[Index].IsEmpty() ? FString(TEXT("it docks on no edge")) : Notes[Index];
		UE_CLOG(!Inputs.bQuiet, LogAcUi, Log, TEXT("Docking: %s opens undocked beside %s (%s) in a %.0fx%.0f layout"),
			*Window.Id.ToString(), *Inputs.HostId.ToString(), *Window.UndockNote,
			Inputs.ViewportUnits.X, Inputs.ViewportUnits.Y);
	}
	return Layout;
}

bool UAcUiWindowManager::IsDockHost(FName Id)
{
	return !Id.IsNone() && AcUiPanels::GetDescriptors().ContainsByPredicate(
		[Id](const FAcUiPanelDescriptor& Descriptor) { return Descriptor.DockHost == Id; });
}

FAcUiDockInputs UAcUiWindowManager::MakeDockInputs(const FAcUiDockGroupFacts& Facts, const FVector2D& ViewportUnits)
{
	FAcUiDockInputs Inputs;
	Inputs.ViewportUnits = ViewportUnits;
	Inputs.HostId = Facts.HostId;
	Inputs.HostSize = Facts.HostSize;
	const FAcUiPanelDescriptor* Host = AcUiPanels::FindDescriptor(Facts.HostId);
	const FVector2D RegistryMin = Host != nullptr && Host->MinSize.X > 0.0 ? Host->MinSize : Facts.HostSize;
	Inputs.HostMinSize = Facts.HostMinSize.X > 0.0 && Facts.HostMinSize.Y > 0.0
		? Facts.HostMinSize.ComponentMax(RegistryMin) : RegistryMin;
	Inputs.bHostFixed = Facts.bHostFixed;
	// Where the host is (a fixed one's saved place, a movable one left in place), else its home step:
	// the same arithmetic the canvas and the cascade place it by.
	Inputs.HostTopLeft = Facts.bHostAnchored
		? AcUiLayoutCheck::ArrangeSavedAnchor(Facts.HostAnchor, Facts.HostSize, ViewportUnits).Min
		: ComputeDefaultWindowTopLeft(ViewportUnits, Facts.HostSize, Facts.HomeStep);
	for (const TPair<FName, FVector2D>& Entry : Facts.Guests)
	{
		FAcUiDockGuestInput Guest;
		if (DescribeDockGuest(Entry.Key, Guest))
		{
			// Its own size now (a resize this session), never below its minimum.
			if (Entry.Value.X > 0.0 && Entry.Value.Y > 0.0)
			{
				Guest.Size = Entry.Value.ComponentMax(Guest.MinSize);
			}
			Inputs.Guests.Add(MoveTemp(Guest));
		}
	}
	return Inputs;
}

bool FAcUiDockInputs::operator==(const FAcUiDockInputs& Other) const
{
	if (!ViewportUnits.Equals(Other.ViewportUnits, 0.001) || HostId != Other.HostId ||
		!HostSize.Equals(Other.HostSize, 0.001) || !HostMinSize.Equals(Other.HostMinSize, 0.001) ||
		!HostTopLeft.Equals(Other.HostTopLeft, 0.001) || bHostFixed != Other.bHostFixed ||
		Guests.Num() != Other.Guests.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Guests.Num(); ++Index)
	{
		const FAcUiDockGuestInput& A = Guests[Index];
		const FAcUiDockGuestInput& B = Other.Guests[Index];
		if (A.Id != B.Id || !A.Size.Equals(B.Size, 0.001) || !A.MinSize.Equals(B.MinSize, 0.001) ||
			A.Edges != B.Edges || A.bCombatContext != B.bCombatContext)
		{
			return false;
		}
	}
	return true;
}

FAcUiDockTransition FAcUiDockHostState::GuestJoined(FName Guest)
{
	FAcUiDockTransition Transition;
	if (Guest.IsNone() || Guests.Contains(Guest))
	{
		return Transition;
	}
	Guests.Add(Guest);
	if (!bHostOpen)
	{
		// The host opens for its guests, every open one an opener (one the player's close left
		// undocked included), and they all dock.
		bHostOpen = true;
		bGuestsHeldUndocked = false;
		OpenedBy = Guests;
		Transition.Host = EAcUiDockHostAction::Open;
		Transition.Dock = Guests;
		return Transition;
	}
	if (!OpenedBy.IsEmpty())
	{
		// Opened by its guests: one more opener, so the host stays until this one leaves too.
		OpenedBy.Add(Guest);
	}
	Transition.Dock.Add(Guest);
	return Transition;
}

FAcUiDockTransition FAcUiDockHostState::GuestLeft(FName Guest)
{
	FAcUiDockTransition Transition;
	if (Guests.Remove(Guest) == 0)
	{
		return Transition;
	}
	const bool bOpenedByGuests = !OpenedBy.IsEmpty();
	OpenedBy.Remove(Guest);
	if (Guests.IsEmpty())
	{
		bGuestsHeldUndocked = false;
	}
	// Only a host its guests opened closes with them; one the player opened stays.
	if (bHostOpen && bOpenedByGuests && OpenedBy.IsEmpty())
	{
		bHostOpen = false;
		Transition.Host = EAcUiDockHostAction::Close;
	}
	return Transition;
}

FAcUiDockTransition FAcUiDockHostState::HostClosedByPlayer()
{
	FAcUiDockTransition Transition;
	if (!bHostOpen)
	{
		return Transition;
	}
	// The player's own close closes nothing else: the guests stay open where they are, undocked.
	bHostOpen = false;
	OpenedBy.Reset();
	bGuestsHeldUndocked = !Guests.IsEmpty();
	Transition.UndockInPlace = Guests;
	return Transition;
}

FAcUiDockTransition FAcUiDockHostState::HostOpenedByPlayer()
{
	FAcUiDockTransition Transition;
	if (bHostOpen)
	{
		return Transition;
	}
	// The player owns it now, so it never closes on its own; its open guests dock again.
	bHostOpen = true;
	OpenedBy.Reset();
	bGuestsHeldUndocked = false;
	Transition.Dock = Guests;
	return Transition;
}
