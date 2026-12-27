#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcHudPanel.h"
#include "AcHudVisibility.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiWindowFrame.h"
#include "MattekarPlayerSettings.h"

#include "Algo/StableSort.h"
#include "Components/PanelWidget.h"
#include "Components/Widget.h"

// ADR 0046 P3-17a: docking at runtime. SyncWindow only records that a dock host or guest opened or
// closed; the Slate pre-tick (ApplyDocking) decides with FAcUiDockHostState, runs the host's Open or
// Close hook, undocks in place the guests the player's close left open, and orders each group (the
// host, then its guests) together in the stack. Each member's tick then asks where it goes
// (ResolveDockedPlacement), on its own canvas. A window the player placed (IsPlacedByPlayer) is never
// moved or resized by docking: a saved host keeps its place and size, and a guest the player dragged
// away (saved with `detached`) opens where the player put it. A guest's anchor without `detached` --
// every entry written before docking -- stays in the file but does not keep it from docking.

namespace AcUiDockingRuntime
{
	/** How far a docked frame counts past a seam it shares, for IsPointerOverHud (layout units). */
	constexpr double SeamSlack = 1.0;

	FName DockHostOf(FName Id)
	{
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
		return Descriptor != nullptr && !Descriptor->DockEdges.IsEmpty() ? Descriptor->DockHost : NAME_None;
	}

	bool IsOpen(const UAcHudPanel* Panel)
	{
		return Panel != nullptr && Panel->IsInViewport() && Panel->IsVisible();
	}

	FAcUiDockTransition Apply(FAcUiDockHostState& State, const TPair<EAcUiDockEvent, FName>& Event)
	{
		switch (Event.Key)
		{
		case EAcUiDockEvent::GuestJoined: return State.GuestJoined(Event.Value);
		case EAcUiDockEvent::GuestLeft: return State.GuestLeft(Event.Value);
		case EAcUiDockEvent::HostOpenedByPlayer: return State.HostOpenedByPlayer();
		case EAcUiDockEvent::HostClosedByPlayer: return State.HostClosedByPlayer();
		}
		return FAcUiDockTransition();
	}

	/** Where the next pre-tick will be: the pending transitions applied to a copy (pure). */
	FAcUiDockHostState Preview(const FAcUiDockRuntime& Dock)
	{
		FAcUiDockHostState State = Dock.State;
		for (const TPair<EAcUiDockEvent, FName>& Event : Dock.Pending)
		{
			Apply(State, Event);
		}
		return State;
	}
}

UAcHudPanel* UAcUiWindowManager::FindPresentedPanel(FName Id) const
{
	UAcHudPanel* Found = nullptr;
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : PresentedPanels)
	{
		UAcHudPanel* Panel = Entry.Get();
		if (Panel != nullptr && Panel->GetHudPanelId() == Id)
		{
			// The one on the viewport, as the registry reaches it (Present's first come, first served).
			if (Panel->IsInViewport())
			{
				return Panel;
			}
			Found = Found != nullptr ? Found : Panel;
		}
	}
	return Found;
}

bool UAcUiWindowManager::IsDockGuest(FName Id)
{
	return !AcUiDockingRuntime::DockHostOf(Id).IsNone();
}

bool UAcUiWindowManager::IsPlacedByPlayer(const UAcHudPanel& Panel) const
{
	switch (Panel.GetPlacementOrigin())
	{
	case EAcHudPlacementOrigin::Player:
		// A drag this session (a host's resize too; a guest's resize is only a size).
		return true;
	case EAcHudPlacementOrigin::Docked:
		// Docking placed it this session: a re-dock outranks the entry until the next profile push.
		return false;
	case EAcHudPlacementOrigin::Saved:
		// The profile's place: a host's is the player's; a guest's only when saved as dragged away.
		return !IsDockGuest(Panel.GetHudPanelId()) || Panel.IsSavedDetached();
	default:
		break;
	}
	const FName Id = Panel.GetHudPanelId();
	const FAcLayoutEntry* Entry = LayoutProfiles.IsActive() ? LayoutProfiles.Find(Id) : nullptr;
	if (Entry == nullptr || !Entry->bHasAnchor)
	{
		return false;
	}
	// A host's saved place is the player's; a guest's only when saved as dragged away from its host.
	return !IsDockGuest(Id) || (Entry->bHasDetached && Entry->bDetached);
}

bool UAcUiWindowManager::IsDockingEnabled() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (DockingEnabledForTesting.IsSet())
	{
		return DockingEnabledForTesting.GetValue();
	}
#endif
	const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get();
	return Settings != nullptr && Settings->GetWindowDocking();
}

void UAcUiWindowManager::FreeDockGuestsInPlace(FName HostId)
{
	FAcUiDockRuntime* Dock = Docks.Find(HostId);
	if (Dock == nullptr || !Dock->bGrouped)
	{
		return;
	}
	for (const FName Member : Dock->Members)
	{
		UAcHudPanel* Panel = Member != HostId ? FindPresentedPanel(Member) : nullptr;
		if (Panel != nullptr && Panel->FreeDockedInPlace())
		{
			UE_LOG(LogAcUi, Log, TEXT("Docking: %s left in place as %s moves (Window Docking off)"), *Member.ToString(),
				*HostId.ToString());
		}
	}
	// The next pre-tick breaks the group up (its guests are the player's now) and clears the seams.
}

bool UAcUiWindowManager::QueueDockTransition(const UAcHudPanel& Panel, bool bOpened)
{
	const FName Id = Panel.GetHudPanelId();
	const FName Host = AcUiDockingRuntime::DockHostOf(Id);
	if (!Host.IsNone())
	{
		Docks.FindOrAdd(Host).Pending.Emplace(bOpened ? EAcUiDockEvent::GuestJoined : EAcUiDockEvent::GuestLeft, Id);
		return bOpened;
	}
	if (!IsDockHost(Id))
	{
		return false;
	}
	FAcUiDockRuntime& Dock = Docks.FindOrAdd(Id);
	if (!bDockDrivingHost)
	{
		// Docking's own open or close records no player transition.
		Dock.Pending.Emplace(bOpened ? EAcUiDockEvent::HostOpenedByPlayer : EAcUiDockEvent::HostClosedByPlayer, Id);
	}
	if (!bOpened)
	{
		return false;
	}
	// A host that opens with guests to dock (docking opened it, or the player did) is placed with
	// them; one whose guests the player all placed takes the cascade like any window.
	const FAcUiDockHostState State = AcUiDockingRuntime::Preview(Dock);
	return State.Guests.ContainsByPredicate([this](FName Guest)
	{
		const UAcHudPanel* GuestPanel = FindPresentedPanel(Guest);
		return AcUiDockingRuntime::IsOpen(GuestPanel) && !IsPlacedByPlayer(*GuestPanel);
	});
}

int32 UAcUiWindowManager::ApplyDocking()
{
	// A re-dock highlight outlives no drag: its guest closed, or the drag ended somewhere else.
	const UAcHudPanel* SnapGuest = DockSnapGuest.Get();
	if (!DockSnapHost.IsNone() && (SnapGuest == nullptr || !AcUiDockingRuntime::IsOpen(SnapGuest) ||
		!SnapGuest->IsDraggingLayout()))
	{
		ClearDockSnapTarget();
	}
	int32 Applied = 0;
	TArray<FName> Hosts;
	Docks.GetKeys(Hosts);
	for (const FName HostId : Hosts)
	{
		// Found again for each host: a hook may record another host's transition.
		if (FAcUiDockRuntime* Dock = Docks.Find(HostId))
		{
			Applied += ApplyDockHost(HostId, *Dock);
		}
	}
	return Applied;
}

bool UAcUiWindowManager::DoGuestsOpenHost(const TArray<FName>& Openers) const
{
	bool bOpenWhenLooting = true;
#if WITH_DEV_AUTOMATION_TESTS
	if (OpenInventoryWhenLootingForTesting.IsSet())
	{
		bOpenWhenLooting = OpenInventoryWhenLootingForTesting.GetValue();
	}
	else
#endif
	if (const UMattekarPlayerSettings* Settings = UMattekarPlayerSettings::Get())
	{
		bOpenWhenLooting = Settings->GetOpenInventoryWhenLooting();
	}
	static const FName LootWindowId(TEXT("ExternalContainer"));
	return bOpenWhenLooting || Openers.ContainsByPredicate([](FName Opener) { return Opener != LootWindowId; });
}

bool UAcUiWindowManager::IsOriginalViewPresented() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (bOriginalViewPresentedForTesting)
	{
		return true;
	}
#endif
	const UAcBridgeSubsystem* Owner = Bridge.Get();
	return AcHudVisibility::IsOriginalViewPresented(Owner ? Owner->GetWorld() : nullptr);
}

int32 UAcUiWindowManager::ApplyDockHost(FName HostId, FAcUiDockRuntime& Dock)
{
	using namespace AcUiDockingRuntime;
	UAcHudPanel* Host = FindPresentedPanel(HostId);
	TArray<TPair<EAcUiDockEvent, FName>> Events = MoveTemp(Dock.Pending);
	Dock.Pending.Reset();
	bool bDockingOpens = false;
	bool bDockingCloses = false;
	bool bPlayerClosedHost = false;
	TArray<FName> UndockInPlace;
	const auto Run = [&](const TPair<EAcUiDockEvent, FName>& Event)
	{
		const FAcUiDockTransition Transition = Apply(Dock.State, Event);
		if (Transition.Host != EAcUiDockHostAction::None)
		{
			bDockingOpens = Transition.Host == EAcUiDockHostAction::Open;
			bDockingCloses = Transition.Host == EAcUiDockHostAction::Close;
		}
		bPlayerClosedHost |= Event.Key == EAcUiDockEvent::HostClosedByPlayer;
		UndockInPlace.Append(Transition.UndockInPlace);
	};
	for (const TPair<EAcUiDockEvent, FName>& Event : Events)
	{
		Run(Event);
	}
	// A guest taken off the viewport without being hidden first left no visibility event.
	int32 Applied = Events.Num();
	for (const FName Guest : TArray<FName>(Dock.State.Guests))
	{
		if (!IsOpen(FindPresentedPanel(Guest)))
		{
			Run(TPair<EAcUiDockEvent, FName>(EAcUiDockEvent::GuestLeft, Guest));
			++Applied;
		}
	}
	// Likewise a host taken away (its domain tore its window down leaving the world): closed.
	if (Dock.State.bHostOpen && !bDockingOpens && !IsOpen(Host))
	{
		Run(TPair<EAcUiDockEvent, FName>(EAcUiDockEvent::HostClosedByPlayer, HostId));
		++Applied;
	}
	for (const FName Guest : UndockInPlace)
	{
		if (UAcHudPanel* Panel = FindPresentedPanel(Guest))
		{
			// The player closed the host: the guest stays open where it is, undocked.
			Panel->EndDockedPlacement(EAcHudDockEnd::InPlace);
		}
	}

	// The host opens or closes for its guests here, never inside a visibility delegate; its own
	// SyncWindow then records no player transition (bDockDrivingHost).
	const FAcUiWindowHooks* Hooks = FindWindowHooks(HostId);
	// #6481: docking is a Remastered convenience. While Original View is presented its windows are retail's, and the
	// host's open state is the player's own there: a guest neither opens nor closes it.
	const bool bPlayerOwnsHost = IsOriginalViewPresented();
	// #8672: with Open Inventory When Looting off, a loot window opening alone leaves the Inventory closed too.
	const bool bOpenRefused = bDockingOpens && !DoGuestsOpenHost(Dock.State.OpenedBy);
	if ((bPlayerOwnsHost || bOpenRefused) && bDockingOpens && Dock.State.bHostOpen && !IsOpen(Host))
	{
		// Left closed: its guests stay undocked until it opens, as after the player's close.
		Dock.State.HostClosedByPlayer();
		if (bOpenRefused && !bPlayerOwnsHost)
		{
			// Their open took no cascade step (docking was to place them): one with no place yet this session
			// takes a free step, as any window does, rather than its authored corner over the chat.
			for (const FName Guest : Dock.State.Guests)
			{
				UAcHudPanel* Panel = FindPresentedPanel(Guest);
				if (IsOpen(Panel) && !Panel->HasSessionPlacement())
				{
					Panel->RequestDefaultPlacement(FindFreeCascadeStep(Panel));
				}
			}
		}
	}
	else if (bPlayerOwnsHost && bDockingCloses && !Dock.State.bHostOpen && IsOpen(Host))
	{
		// Left open: the player has it now, so it no longer closes with its guests.
		Dock.State.HostOpenedByPlayer();
	}
	else if (bDockingOpens && Dock.State.bHostOpen && !IsOpen(Host))
	{
		FAcUiControlOutcome Outcome;
		{
			TGuardValue<bool> Driving(bDockDrivingHost, true);
			if (Hooks != nullptr && Hooks->Open)
			{
				Hooks->Open(INDEX_NONE, Outcome);
			}
		}
		if (IsOpen(Host))
		{
			UE_LOG(LogAcUi, Log, TEXT("Docking: %s opened for %s"), *HostId.ToString(),
				*FString::JoinBy(Dock.State.OpenedBy, TEXT(", "), [](FName Id) { return Id.ToString(); }));
		}
		else
		{
			// It could not open (the Inventory has no inventory yet): its guests stay undocked until
			// it opens, as after the player's close.
			UE_LOG(LogAcUi, Warning, TEXT("Docking: %s did not open for its guests (%s); they stay undocked"),
				*HostId.ToString(), Outcome.Via.IsEmpty() ? TEXT("no open hook") : *Outcome.Via);
			Dock.State.HostClosedByPlayer();
		}
	}
	else if (bDockingCloses && !Dock.State.bHostOpen && IsOpen(Host))
	{
		FAcUiControlOutcome Outcome;
		TGuardValue<bool> Driving(bDockDrivingHost, true);
		if (Hooks != nullptr && Hooks->Close && Hooks->Close(Outcome))
		{
			UE_LOG(LogAcUi, Log, TEXT("Docking: %s closed with its last guest"), *HostId.ToString());
		}
	}

	// The group: an open host and the open guests the player has not placed.
	const bool bWasGrouped = Dock.bGrouped;
	Dock.Members.Reset();
	if (Dock.State.bHostOpen && IsOpen(Host))
	{
		for (const FName Guest : Dock.State.Guests)
		{
			const UAcHudPanel* Panel = FindPresentedPanel(Guest);
			if (IsOpen(Panel) && !IsPlacedByPlayer(*Panel))
			{
				Dock.Members.Add(Guest);
			}
		}
	}
	Dock.bGrouped = !Dock.Members.IsEmpty();
	Dock.bHostInFront &= Dock.bGrouped;
	if (Dock.bGrouped)
	{
		Dock.Members.Insert(HostId, 0);
	}
	if (Dock.bGrouped && !bWasGrouped && Host != nullptr && !IsPlacedByPlayer(*Host))
	{
		// A movable host's home: the cascade step it opened on; for one docking opened, the step a
		// window opening now would take. It lasts while only docking places the host -- a group that
		// re-forms around a host docking left in place goes back to the same place rather than
		// creeping along -- until something else places it (the cascade, a profile, the player, or
		// docking closing it). A home another open window holds is given up for a free step, as a
		// reopened window's is (PlaceWindowIfUnplaced), so the pair never opens over its title bar.
		const bool bKeepHome = Dock.bHomeCaptured && Host->GetPlacementOrigin() == EAcHudPlacementOrigin::Docked;
		const int32 Step = bKeepHome ? Dock.HomeStep : Host->GetDefaultPlacementStep();
		TSet<int32> Held;
		CollectHeldCascadeSteps(Held, [&Dock](const UAcHudPanel& Panel)
		{
			return Dock.Members.Contains(Panel.GetHudPanelId());
		});
		Dock.bHomeCaptured = true;
		Dock.HomeStep = Step != INDEX_NONE && !Held.Contains(Step) ? Step : NextFreeCascadeStep(Held);
	}
	else if (!Dock.bGrouped && bWasGrouped)
	{
		// The group broke up: a host still open stays where docking left it, at its own size; one
		// the player closed keeps that place for its reopening; one docking closed starts afresh.
		if (Host != nullptr)
		{
			Host->EndDockedPlacement(IsOpen(Host) || bPlayerClosedHost ? EAcHudDockEnd::InPlace : EAcHudDockEnd::Restore);
		}
		ApplyDockSeams(Dock, true);
		Dock.bHasLayout = false;
		Dock.LastLogged.Reset();
	}

	// The group together in the stack, where its topmost window was: the host, then its guests.
	TArray<UAcHudPanel*> Group;
	if (Dock.bGrouped && Host != nullptr && FindDockGroup(*Host, Group))
	{
		if (IsHostInFront(Dock))
		{
			Group.RemoveAt(0);
			Group.Add(FindStackedWindow(HostId));
		}
		int32 Top = INDEX_NONE;
		for (UAcHudPanel* Member : Group)
		{
			Top = FMath::Max(Top, GetStackIndex(Member));
		}
		TArray<TWeakObjectPtr<UAcHudPanel>> Ordered;
		for (int32 Index = 0; Index < WindowStack.Num(); ++Index)
		{
			if (Group.Contains(WindowStack[Index].Get()))
			{
				if (Index == Top)
				{
					for (UAcHudPanel* Member : Group)
					{
						Ordered.Add(Member);
					}
				}
				continue;
			}
			Ordered.Add(WindowStack[Index]);
		}
		if (Ordered != WindowStack)
		{
			WindowStack = MoveTemp(Ordered);
			bStackDirty = true;
		}
	}
	return Applied;
}

bool UAcUiWindowManager::IsHostInFront(const FAcUiDockRuntime& Dock)
{
	return Dock.bHostInFront && Dock.bGrouped && Dock.bHasLayout && Dock.Layout.Guests.ContainsByPredicate(
		[&Dock](const FAcUiDockedWindow& Guest) { return Dock.Members.Contains(Guest.Id) && !Guest.IsDocked(); });
}

bool UAcUiWindowManager::FindDockGroup(const UAcHudPanel& Panel, TArray<UAcHudPanel*>& OutGroup) const
{
	OutGroup.Reset();
	const FName Id = Panel.GetHudPanelId();
	for (const TPair<FName, FAcUiDockRuntime>& Pair : Docks)
	{
		const FAcUiDockRuntime& Dock = Pair.Value;
		if (!Dock.bGrouped || !Dock.Members.Contains(Id))
		{
			continue;
		}
		for (const FName Member : Dock.Members)
		{
			if (UAcHudPanel* Stacked = FindStackedWindow(Member))
			{
				OutGroup.Add(Stacked);
			}
		}
		if (OutGroup.Num() < 2 || OutGroup[0]->GetHudPanelId() != Pair.Key)
		{
			OutGroup.Reset();
			return false;
		}
		// The host first, then its guests in their stack order.
		TArray<UAcHudPanel*> Guests(OutGroup.GetData() + 1, OutGroup.Num() - 1);
		Algo::StableSortBy(Guests, [this](const UAcHudPanel* Guest) { return GetStackIndex(Guest); });
		OutGroup.SetNum(1);
		OutGroup.Append(Guests);
		return true;
	}
	return false;
}

int32 UAcUiWindowManager::FindDockHomeStep(const UAcHudPanel& Panel) const
{
	// The same span BuildDockGroupFacts places the host on its home for.
	const FAcUiDockRuntime* Dock = Docks.Find(Panel.GetHudPanelId());
	return Dock != nullptr && Dock->bHomeCaptured && !IsPlacedByPlayer(Panel) &&
		(Dock->bGrouped || Panel.GetPlacementOrigin() == EAcHudPlacementOrigin::Docked) ? Dock->HomeStep : INDEX_NONE;
}

FAcUiDockGroupFacts UAcUiWindowManager::BuildDockGroupFacts(FName HostId, const FAcUiDockRuntime& Dock,
	const FAcUiDockHostState& State, const UAcHudPanel* Joining) const
{
	using namespace AcUiDockingRuntime;
	FAcUiDockGroupFacts Facts;
	Facts.HostId = HostId;
	const UAcHudPanel* Host = FindPresentedPanel(HostId);
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(HostId);
	Facts.HostSize = Host != nullptr ? Host->GetDockOwnSize() : FVector2D::ZeroVector;
	if ((Facts.HostSize.X <= 1.0 || Facts.HostSize.Y <= 1.0) && Descriptor != nullptr)
	{
		Facts.HostSize = Descriptor->DefaultSize;
	}
	Facts.HostMinSize = Host != nullptr ? Host->GetEffectiveResizeMinimumSize() : FVector2D::ZeroVector;
	FVector2D Anchor;
	if (Host != nullptr && IsPlacedByPlayer(*Host))
	{
		// Where the player put it: docking never moves or resizes it.
		Facts.bHostFixed = true;
		Facts.bHostAnchored = true;
		if (!Host->GetSavedLayoutAnchor(Anchor) && Host->HudLayoutRoot != nullptr && Host->HudLayoutRoot->GetParent() != nullptr)
		{
			const FGeometry& Parent = Host->HudLayoutRoot->GetParent()->GetCachedGeometry();
			const FVector2D ParentSize = FVector2D(Parent.GetLocalSize());
			const FGeometry& Frame = Host->HudLayoutRoot->GetCachedGeometry();
			const FVector2D Centre = FVector2D(Parent.AbsoluteToLocal(Frame.GetAbsolutePosition())) +
				FVector2D(Frame.GetLocalSize()) * 0.5;
			Anchor = ParentSize.X > 1.0 && ParentSize.Y > 1.0 ? Centre / ParentSize : FVector2D(0.5, 0.5);
		}
		Facts.HostAnchor = Anchor;
	}
	else if (Dock.bHomeCaptured && Host != nullptr &&
		(Dock.bGrouped || Host->GetPlacementOrigin() == EAcHudPlacementOrigin::Docked))
	{
		// The group's home while it lasts (a profile push that names no place for the host puts it
		// back there), and after it while only docking has placed the host.
		Facts.HomeStep = Dock.HomeStep;
	}
	else if (IsOpen(Host) && Host->GetDefaultPlacementStep() != INDEX_NONE)
	{
		// Before its group forms (a guest's first frame): the step the host opened on.
		Facts.HomeStep = Host->GetDefaultPlacementStep();
	}
	for (const FName Guest : State.Guests)
	{
		const UAcHudPanel* Panel = FindPresentedPanel(Guest);
		if (IsOpen(Panel) && (Panel == Joining || !IsPlacedByPlayer(*Panel)))
		{
			Facts.Guests.Emplace(Guest, Panel->GetDockOwnSize());
		}
	}
	return Facts;
}

void UAcUiWindowManager::UpdateDockLayout(FName HostId, FAcUiDockRuntime& Dock, const FAcUiDockHostState& State,
	const FVector2D& Canvas)
{
	FAcUiDockInputs Inputs = MakeDockInputs(BuildDockGroupFacts(HostId, Dock, State), Canvas);
	Inputs.bQuiet = true;
	if (Dock.bHasLayout && Inputs == Dock.Inputs)
	{
		return;
	}
	Dock.Inputs = Inputs;
	Dock.Layout = ComputeDockedLayout(Inputs);
	Dock.bHasLayout = true;
	// Logged once per change of which guests are undocked and why, not every frame.
	FString Undocked;
	for (const FAcUiDockedWindow& Window : Dock.Layout.Guests)
	{
		if (!Window.IsDocked())
		{
			Undocked += FString::Printf(TEXT("%s%s (%s)"), Undocked.IsEmpty() ? TEXT("") : TEXT("; "),
				*Window.Id.ToString(), *Window.UndockNote);
		}
	}
	if (Undocked != Dock.LastLogged)
	{
		UE_CLOG(!Undocked.IsEmpty(), LogAcUi, Log, TEXT("Docking: undocked beside %s in a %.0fx%.0f layout: %s"),
			*HostId.ToString(), Canvas.X, Canvas.Y, *Undocked);
		Dock.LastLogged = Undocked;
	}
	ApplyDockSeams(Dock, false);
}

void UAcUiWindowManager::ApplyDockSeams(FAcUiDockRuntime& Dock, bool bClear)
{
	using AcUiDockingRuntime::SeamSlack;
	for (const FName Id : Dock.SeamPanels)
	{
		if (UAcHudPanel* Panel = FindPresentedPanel(Id))
		{
			Panel->SetDockSeamSlack({});
			if (UAcUiWindowFrame* Frame = Panel->GetWindowFrame())
			{
				Frame->SetDockedEdges({}, true);
			}
		}
	}
	Dock.SeamPanels.Reset();
	if (bClear || !Dock.bHasLayout || !Dock.bGrouped)
	{
		return;
	}
	// The seams are the spans the frames share; each frame also counts a unit past its own spans.
	const FBox2D& Host = Dock.Layout.HostRect;
	const FVector2D HostSize = Host.GetSize();
	TArray<FAcUiFrameSeam> HostSeams;
	TArray<FBox2D> HostSlack;
	for (const FAcUiDockedWindow& Window : Dock.Layout.Guests)
	{
		UAcHudPanel* Panel = FindPresentedPanel(Window.Id);
		if (!Window.IsDocked() || Panel == nullptr)
		{
			continue;
		}
		const FBox2D& Rect = Window.Rect;
		const FVector2D Size = Rect.GetSize();
		TArray<FAcUiFrameSeam> Seams;
		TArray<FBox2D> Slack;
		if (Window.Edge == EAcUiDockEdge::Below)
		{
			const double From = FMath::Max(Rect.Min.X, Host.Min.X);
			const double To = FMath::Min(Rect.Max.X, Host.Max.X);
			Seams.Add({EAcUiFrameSide::Top, static_cast<float>(From - Rect.Min.X), static_cast<float>(To - Rect.Min.X)});
			HostSeams.Add({EAcUiFrameSide::Bottom, static_cast<float>(From - Host.Min.X), static_cast<float>(To - Host.Min.X)});
			Slack.Emplace(FVector2D(From - Rect.Min.X, -SeamSlack), FVector2D(To - Rect.Min.X, 0.0));
			HostSlack.Emplace(FVector2D(From - Host.Min.X, HostSize.Y), FVector2D(To - Host.Min.X, HostSize.Y + SeamSlack));
		}
		else
		{
			const double From = FMath::Max(Rect.Min.Y, Host.Min.Y);
			const double To = FMath::Min(Rect.Max.Y, Host.Max.Y);
			Seams.Add({EAcUiFrameSide::Right, static_cast<float>(From - Rect.Min.Y), static_cast<float>(To - Rect.Min.Y)});
			HostSeams.Add({EAcUiFrameSide::Left, static_cast<float>(From - Host.Min.Y), static_cast<float>(To - Host.Min.Y)});
			Slack.Emplace(FVector2D(Size.X, From - Rect.Min.Y), FVector2D(Size.X + SeamSlack, To - Rect.Min.Y));
			HostSlack.Emplace(FVector2D(-SeamSlack, From - Host.Min.Y), FVector2D(0.0, To - Host.Min.Y));
		}
		Panel->SetDockSeamSlack(MoveTemp(Slack));
		if (UAcUiWindowFrame* Frame = Panel->GetWindowFrame())
		{
			// The guest leaves its hairline out along the seam: the host's is the one line.
			Frame->SetDockedEdges(Seams, false);
		}
		Dock.SeamPanels.Add(Window.Id);
	}
	if (UAcHudPanel* HostPanel = FindPresentedPanel(Dock.Inputs.HostId); HostPanel != nullptr && !HostSeams.IsEmpty())
	{
		HostPanel->SetDockSeamSlack(MoveTemp(HostSlack));
		if (UAcUiWindowFrame* Frame = HostPanel->GetWindowFrame())
		{
			Frame->SetDockedEdges(HostSeams, true);
		}
		Dock.SeamPanels.Add(Dock.Inputs.HostId);
	}
}

bool UAcUiWindowManager::ResolveDockedPlacement(const UAcHudPanel& Panel, const FVector2D& Canvas,
	FAcUiDockPlacement& OutPlacement)
{
	using namespace AcUiDockingRuntime;
	OutPlacement = FAcUiDockPlacement();
	const FName Id = Panel.GetHudPanelId();
	const bool bHost = IsDockHost(Id);
	const FName HostId = bHost ? Id : DockHostOf(Id);
	FAcUiDockRuntime* Dock = HostId.IsNone() ? nullptr : Docks.Find(HostId);
	// A host that leaves docking stays where docking left it (the pre-tick decides otherwise when it
	// closes the host); so does a guest whose host the player closed.
	OutPlacement.bEndInPlace = bHost;
	if (Dock == nullptr || IsPlacedByPlayer(Panel))
	{
		return false;
	}
	// As the last pre-tick decided it (a window that opened since docks from the next one; one opened
	// in the world tick, as a container, a vendor or a salvage session is, docks before it first paints).
	const FAcUiDockHostState& State = Dock->State;
	OutPlacement.bEndInPlace = bHost || State.bGuestsHeldUndocked;
	if (!Dock->bGrouped || !Dock->Members.Contains(Id))
	{
		return false;
	}
	UpdateDockLayout(HostId, *Dock, State, Canvas);
	if (bHost)
	{
		// A movable host goes with its guests (a host the player placed returned false above).
		OutPlacement.Rect = Dock->Layout.HostRect;
		return !Dock->Layout.Guests.IsEmpty();
	}
	const FAcUiDockedWindow* Window = Dock->Layout.Guests.FindByPredicate(
		[Id](const FAcUiDockedWindow& Candidate) { return Candidate.Id == Id; });
	if (Window != nullptr && !Window->IsDocked() &&
		(Window->UndockReason == EAcUiUndockReason::NoRoom || Window->UndockReason == EAcUiUndockReason::EdgeHeld))
	{
		// #1856: a guest with no room to dock opens where it would (its saved or authored place) and may
		// overlap its host, but never over the start of the host's title bar, so both stay grabbable. A
		// session place (the frame's size kept), never saved; a guest the player placed returned above.
		FBox2D Undocked(ForceInit);
		FVector2D TopLeft = FVector2D::ZeroVector;
		if (Panel.ComputeUndockedRect(Canvas, Undocked) &&
			ComputeHostTitleBarClearTopLeft(Canvas, Dock->Layout.HostRect, Undocked, TopLeft))
		{
			OutPlacement.Rect = FBox2D(TopLeft, TopLeft + Undocked.GetSize());
			return true;
		}
		return false;
	}
	if (Window == nullptr || !Window->IsDocked())
	{
		return false;
	}
	OutPlacement.Rect = Window->Rect;
	OutPlacement.bGuest = true;
	return true;
}

bool UAcUiWindowManager::DescribeDock(FName Id, FAcUiDockReport& OutReport) const
{
	using namespace AcUiDockingRuntime;
	OutReport = FAcUiDockReport();
	const bool bHost = IsDockHost(Id);
	const FName HostId = bHost ? Id : DockHostOf(Id);
	if (HostId.IsNone())
	{
		return false;
	}
	const FAcUiDockRuntime* Dock = Docks.Find(HostId);
	if (bHost)
	{
		OutReport.SnapTarget = DockSnapFrame.IsValid() && DockSnapHost == Id ? DockSnapEdge : EAcUiDockEdge::None;
		if (Dock != nullptr)
		{
			OutReport.Guests = Dock->State.Guests;
			OutReport.bOpenedByDocking = Dock->State.bHostOpen && !Dock->State.OpenedBy.IsEmpty();
			OutReport.bHost = Dock->bGrouped;
			if (Dock->bGrouped)
			{
				OutReport.Group = BuildDockGroupFacts(HostId, *Dock, Dock->State);
			}
		}
		return true;
	}
	OutReport.Host = HostId;
	const UAcHudPanel* Panel = FindPresentedPanel(Id);
	if (Dock == nullptr || !IsOpen(Panel) || !Dock->State.Guests.Contains(Id))
	{
		return true;
	}
	OutReport.bGuest = true;
	if (!Dock->State.bHostOpen || Dock->State.bGuestsHeldUndocked)
	{
		OutReport.UndockReason = EAcUiUndockReason::HostClosed;
		return true;
	}
	if (IsPlacedByPlayer(*Panel))
	{
		OutReport.UndockReason = EAcUiUndockReason::PlayerPlaced;
		return true;
	}
	const FAcUiDockedWindow* Window = Dock->bHasLayout ? Dock->Layout.Guests.FindByPredicate(
		[Id](const FAcUiDockedWindow& Candidate) { return Candidate.Id == Id; }) : nullptr;
	if (Window != nullptr && Window->IsDocked())
	{
		OutReport.bDocked = true;
		OutReport.Edge = Window->Edge;
		OutReport.Rung = Window->Rung;
	}
	else if (Window != nullptr)
	{
		OutReport.UndockReason = Window->UndockReason;
	}
	return true;
}
