#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcEditHudNameBarPlacement.h"
#include "AcGamepadWindow.h"
#include "AcHudPanel.h"
#include "AcUiHudZones.h"
#include "AcUiPanelRegistry.h"
#include "AcUiPresentation.h"
#include "AcUiThemeOverlays.h"
#include "AcUiZBands.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/GameViewportSubsystem.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	struct FAcHudRowEntry
	{
		const TCHAR* Id;
		AcUiZBands::EHudRow Row;
	};

	/** The HUD panel ids and their rows (AcUiZBands::EHudRow has the order's rationale). */
	constexpr FAcHudRowEntry GAcHudRows[] = {
		{TEXT("Vitals"), AcUiZBands::EHudRow::Vitals},
		{TEXT("Effects"), AcUiZBands::EHudRow::Effects},
		{TEXT("EffectPins"), AcUiZBands::EHudRow::EffectPins},
		{TEXT("Fellowship"), AcUiZBands::EHudRow::Fellowship},
		{TEXT("Radar"), AcUiZBands::EHudRow::Radar},
		{TEXT("LinkStatus"), AcUiZBands::EHudRow::LinkStatus},
		{TEXT("RemoteArrow"), AcUiZBands::EHudRow::RemoteArrow},
		{TEXT("Target"), AcUiZBands::EHudRow::Target},
		{TEXT("Chat"), AcUiZBands::EHudRow::Chat},
		{TEXT("Chat.Combat"), AcUiZBands::EHudRow::ChatCombat},
		{TEXT("JumpBar"), AcUiZBands::EHudRow::JumpBar},
		{TEXT("ItemShortcuts"), AcUiZBands::EHudRow::ItemShortcuts},
		{TEXT("ActionBar"), AcUiZBands::EHudRow::ActionBar},
		{TEXT("MenuBar"), AcUiZBands::EHudRow::MenuBar},
		{TEXT("Experience"), AcUiZBands::EHudRow::Experience},
		{TEXT("WorldTooltip"), AcUiZBands::EHudRow::WorldTooltip},
	};
	static_assert(static_cast<int32>(UE_ARRAY_COUNT(GAcHudRows)) == static_cast<int32>(AcUiZBands::EHudRow::Count),
		"every HUD row has a panel id");

	bool AcWmIsWindowTier(EAcUiTier Tier)
	{
		return Tier == EAcUiTier::Window || Tier == EAcUiTier::Contextual;
	}

	/** A registered Window or Contextual id: it stacks, raises and is reached by Escape. */
	bool AcWmIsWindowId(FName Id)
	{
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
		return Descriptor != nullptr && AcWmIsWindowTier(Descriptor->Tier);
	}

	/**
	 * A panel with no descriptor that carries the kit's window frame: a mod window. It is tier
	 * Window (ADR 0046 P2): it stacks, raises, is always movable and is reached by Escape.
	 */
	bool AcWmIsFramedModWindow(const UAcHudPanel& Panel)
	{
		return Panel.GetWindowFrame() != nullptr && AcUiPanels::FindDescriptor(Panel.GetHudPanelId()) == nullptr;
	}

	/** A registered window, or a framed mod window. */
	bool AcWmIsWindowPanel(const UAcHudPanel& Panel)
	{
		return AcWmIsWindowId(Panel.GetHudPanelId()) || AcWmIsFramedModWindow(Panel);
	}

	/** Shown by its own state (UMG visibility) and on the viewport; ShowHUD is not consulted. */
	bool AcWmIsWindowOpen(const UAcHudPanel& Panel)
	{
		return Panel.IsInViewport() && Panel.IsVisible();
	}

	/** Id's row among the registry's window and contextual descriptors, or INDEX_NONE. */
	int32 AcWmFindWindowRow(FName Id)
	{
		int32 Row = 0;
		for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
		{
			if (!AcWmIsWindowTier(Descriptor.Tier))
			{
				continue;
			}
			if (Descriptor.Id == Id)
			{
				return Row;
			}
			++Row;
		}
		return INDEX_NONE;
	}

	const FAcHudRowEntry* AcWmFindHudRow(FName Id)
	{
		// Every chat tab's window shares Chat.Combat's row, and every split spell bar window (#2590) the spell bar's: HUD
		// elements do not stack.
		const FName RowId = Id != FName(TEXT("Chat")) && AcUiPanels::IsChatTabPanelId(Id) ? FName(TEXT("Chat.Combat"))
			: AcUiPanels::IsSpellBarWindowPanelId(Id) ? FName(TEXT("ActionBar")) : Id;
		for (const FAcHudRowEntry& Entry : GAcHudRows)
		{
			if (RowId == FName(Entry.Id))
			{
				return &Entry;
			}
		}
		return nullptr;
	}

	FAcUiPanelZ AcWmModBandZ()
	{
		return FAcUiPanelZ{AcUiZBands::ModHud, AcUiZBands::ModHudEdit};
	}
}

UAcUiWindowManager* UAcUiWindowManager::Get(const UWorld* World)
{
	const UAcBridgeSubsystem* Bridge =
		World != nullptr ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge != nullptr ? Bridge->GetDomain<UAcUiWindowManager>() : nullptr;
}

bool UAcUiWindowManager::PresentIn(const UAcBridgeSubsystem* Bridge, UAcHudPanel* Panel,
	EAcUiPresentSource Source)
{
	UAcUiWindowManager* Manager =
		Bridge != nullptr ? Bridge->GetDomain<UAcUiWindowManager>() : nullptr;
	if (Manager == nullptr)
	{
		UE_LOG(LogAcUi, Error, TEXT("Panel %s: no window manager to present it"),
			Panel != nullptr ? *Panel->GetHudPanelId().ToString() : TEXT("(null)"));
		return false;
	}
	return Manager->Present(Panel, Source);
}

FName UAcUiWindowManager::ResolvePresentedId(FName Id, EAcUiPresentSource Source)
{
	if (Source == EAcUiPresentSource::ModExtension && AcUiPanels::FindDescriptor(Id) != nullptr)
	{
		return FName(*FString::Printf(TEXT("Mod.%s"), *Id.ToString()));
	}
	return Id;
}

FAcUiPanelZ UAcUiWindowManager::ResolvePanelZ(FName Id, EAcUiPresentSource Source)
{
	// A framed mod panel moves into the window band once Present has built it (the frame is
	// found when its widget is built); until then every mod extension is a HUD extension.
	if (Source == EAcUiPresentSource::ModExtension)
	{
		return AcWmModBandZ();
	}
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
	if (Descriptor == nullptr)
	{
		return AcWmModBandZ();
	}
	if (AcWmIsWindowTier(Descriptor->Tier))
	{
		// Windows stay above the HUD in both layout modes.
		const int32 Z = AcUiZBands::WindowZ(AcWmFindWindowRow(Id));
		return FAcUiPanelZ{Z, Z};
	}
	if (Descriptor->Tier == EAcUiTier::Hud)
	{
		if (Id == AcUiPanels::EditHudPanelId)
		{
			// ADR 0046 P5: the Edit HUD toolbar exists only while editing, over the edited HUD.
			return FAcUiPanelZ{AcUiZBands::EditHudToolbar, AcUiZBands::EditHudToolbar};
		}
		if (Id == TEXT("Notifications"))
		{
			return FAcUiPanelZ{AcUiZBands::GameMessages, AcUiZBands::GameMessages};
		}
		if (Descriptor->DefaultZone == EAcUiZone::Notifications)
		{
			// Above every window in both layout modes (ADR 0046 s1).
			return FAcUiPanelZ{AcUiZBands::Notifications, AcUiZBands::Notifications};
		}
		if (const FAcHudRowEntry* Entry = AcWmFindHudRow(Id))
		{
			return FAcUiPanelZ{AcUiZBands::HudZ(Entry->Row), AcUiZBands::HudEditZ(Entry->Row)};
		}
		return AcWmModBandZ();
	}
	return FAcUiPanelZ();
}

bool UAcUiWindowManager::Present(UAcHudPanel* Panel, EAcUiPresentSource Source)
{
	if (Panel == nullptr)
	{
		return false;
	}
	UGameViewportSubsystem* Viewport = UGameViewportSubsystem::Get();
	if (Viewport == nullptr)
	{
		return false;
	}
	if (IsPresented(Panel))
	{
		// Once per lifetime. A panel taken off the viewport is not put back: its owner creates
		// a new one (the Map does on every open), which keeps the stack's z bookkeeping true.
		if (!Viewport->IsWidgetAdded(Panel))
		{
			UE_LOG(LogAcUi, Warning,
				TEXT("Panel %s was presented and then removed from the viewport; it is not presented again"),
				*Panel->GetHudPanelId().ToString());
			return false;
		}
		return true;
	}
	const FName RequestedId = Panel->GetHudPanelId();
	const FName Id = ResolvePresentedId(RequestedId, Source);
	const FAcUiPanelZ Z = ResolvePanelZ(Id, Source);
	if (!Z.IsValid())
	{
		UE_LOG(LogAcUi, Error, TEXT("Panel %s: a shell id cannot be presented as a panel"),
			*Id.ToString());
		return false;
	}
	if (Id != RequestedId)
	{
		UE_LOG(LogAcUi, Warning,
			TEXT("UI mod panel %s (%s) uses a first-party panel id; it is keyed %s"),
			*RequestedId.ToString(), *Panel->GetClass()->GetPathName(), *Id.ToString());
		Panel->HudPanelId = Id;
	}
	PresentedPanels.RemoveAll([](const TWeakObjectPtr<UAcHudPanel>& Entry) { return !Entry.IsValid(); });
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : PresentedPanels)
	{
		if (Entry->GetHudPanelId() == Id && Entry->IsInViewport())
		{
			// First come, first served: the registry and ac_ui reach the earlier panel.
			UE_LOG(LogAcUi, Warning,
				TEXT("Panel %s (%s): another presented panel already uses this id"),
				*Id.ToString(), *Panel->GetClass()->GetPathName());
			break;
		}
	}
	Panel->ConfigureHudViewportZOrders(Z.Normal, Z.LayoutEdit);
	Panel->PresentingWindowManager = this;
	PresentedPanels.Add(Panel);
	if (Source == EAcUiPresentSource::FirstParty && AcWmIsWindowId(Id))
	{
		// Bound before the add: NativeConstruct (inside AddToViewport) may already show it.
		Panel->OnNativeVisibilityChanged.AddUObject(this,
			&UAcUiWindowManager::HandlePanelVisibilityChanged, TWeakObjectPtr<UAcHudPanel>(Panel));
	}
	if (!Viewport->IsWidgetAdded(Panel))
	{
		Panel->AddToViewport(Panel->IsHudLayoutUnlocked() ? Z.LayoutEdit : Z.Normal);
	}
	// Built now, so a window frame has been adopted: a framed panel with no descriptor is a
	// window, not a HUD extension.
	if (AcWmIsFramedModWindow(*Panel))
	{
		const int32 WindowZ = AcUiZBands::WindowZ(WindowStack.Num());
		Panel->ConfigureHudViewportZOrders(WindowZ, WindowZ);
		Panel->OnNativeVisibilityChanged.AddUObject(this,
			&UAcUiWindowManager::HandlePanelVisibilityChanged, TWeakObjectPtr<UAcHudPanel>(Panel));
	}
	else if (Z.Normal == AcUiZBands::ModHud)
	{
		UE_CLOG(Source == EAcUiPresentSource::FirstParty, LogAcUi, Warning,
			TEXT("Panel %s has no HUD row or window row; it is presented in the mod band"),
			*Id.ToString());
		if (++ModBandCount == 2)
		{
			UE_LOG(LogAcUi, Log,
				TEXT("UI mod panels share viewport z-order %d; later-loaded panels paint above earlier ones"),
				Z.Normal);
		}
	}
	// After the add, so the panel has built its frame: its profile placement, from the start.
	LayoutProfiles.NotePresented(Id);
	if (LayoutProfiles.IsActive())
	{
		Panel->ApplyLayoutEntry(LayoutProfiles.Find(Id));
	}
	SyncWindow(Panel);
	return true;
}

void UAcUiWindowManager::LiftPanel(UAcHudPanel& Panel, bool bLifted)
{
	if (bLifted)
	{
		Panel.ConfigureHudViewportZOrders(AcUiZBands::DraggedPanel, AcUiZBands::DraggedPanel);
		return;
	}
	const FAcUiPanelZ Z = ResolvePanelZ(Panel.GetHudPanelId(), EAcUiPresentSource::FirstParty);
	if (Z.IsValid())
	{
		Panel.ConfigureHudViewportZOrders(Z.Normal, Z.LayoutEdit);
	}
}

void UAcUiWindowManager::RaiseHudPanel(UAcHudPanel& Panel, bool bRaised)
{
	const FAcUiPanelZ Z = ResolvePanelZ(Panel.GetHudPanelId(), EAcUiPresentSource::FirstParty);
	if (Z.IsValid())
	{
		Panel.ConfigureHudViewportZOrders(bRaised ? AcUiZBands::HudRaised : Z.Normal, Z.LayoutEdit);
	}
}

void UAcUiWindowManager::GatherOtherHudFrames(const UAcHudPanel& Panel, TArray<FBox2D>& OutFrames) const
{
	OutFrames.Reset();
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : PresentedPanels)
	{
		const UAcHudPanel* Other = Entry.Get();
		FBox2D Frame(ForceInit);
		if (Other && Other != &Panel && Other->IsInViewport() && !AcWmIsWindowPanel(*Other) &&
			Other->GetHudPanelId() != TEXT("WorldTooltip") && Other->GetEditHudFrame(Frame))
		{
			OutFrames.Add(Frame);
		}
	}
}

bool UAcUiWindowManager::IsPresented(const UAcHudPanel* Panel) const
{
	return Panel != nullptr && PresentedPanels.ContainsByPredicate(
		[Panel](const TWeakObjectPtr<UAcHudPanel>& Entry) { return Entry.Get() == Panel; });
}

static const FName GAcWmEditHudToolbarId(TEXT("EditHud"));

void UAcUiWindowManager::GatherEditHudChromeObstacles(const UAcHudPanel& Panel, TArray<FBox2D>& OutObstacles) const
{
	OutObstacles.Reset();
	const FName PanelId = Panel.GetHudPanelId();
	bool bBeforePanel = true;
	for (const TWeakObjectPtr<UAcHudPanel>& WeakPanel : PresentedPanels)
	{
		const UAcHudPanel* Other = WeakPanel.Get();
		if (Other == &Panel)
		{
			bBeforePanel = false;
			continue;
		}
		if (Other == nullptr || !Other->IsInViewport() || !Other->IsVisible() || Other->IsElementCollapsed() ||
			AcWmIsWindowPanel(*Other))
		{
			continue;
		}
		const FName OtherId = Other->GetHudPanelId();
		// The Edit HUD toolbar takes no HUD layout (it has no frame on the canvas), but a name bar under it could be
		// neither read nor grabbed: its plate, as tooling reports it.
		if (OtherId == GAcWmEditHudToolbarId)
		{
			const FAcHudPanelDiagnostics Toolbar = Other->GetHudPanelDiagnostics();
			FBox2D ToolbarRect(ForceInit);
			if (Toolbar.bHasFrame && Panel.AbsoluteToFrameCanvas(FBox2D(Toolbar.FrameAbsolutePosition,
				Toolbar.FrameAbsolutePosition + Toolbar.FrameAbsoluteSize), ToolbarRect))
			{
				OutObstacles.Add(ToolbarRect);
			}
			continue;
		}
		if (!Other->TakesHudLayout())
		{
			continue;
		}
		FBox2D OtherFrame(ForceInit);
		if (AcUiHudZones::GetHostId(PanelId) != OtherId && AcUiHudZones::GetHostId(OtherId) != PanelId &&
			Other->GetFrameCanvasRect(OtherFrame))
		{
			OutObstacles.Add(OtherFrame);
		}
		if (bBeforePanel)
		{
			for (const FBox2D* Chrome : {&Other->GetEditHudRowCanvasRect(), &Other->GetEditHudGripCanvasRect()})
			{
				if (Chrome->bIsValid)
				{
					OutObstacles.Add(*Chrome);
				}
			}
		}
	}
}

void UAcUiWindowManager::Initialize(UAcBridgeSubsystem& Owner)
{
	Bridge = &Owner;
	if (FSlateApplication::IsInitialized())
	{
		PreTickHandle = FSlateApplication::Get().OnPreTick().AddUObject(
			this, &UAcUiWindowManager::HandleSlatePreTick);
	}
}

void UAcUiWindowManager::Deinitialize()
{
	LayoutProfiles.Deactivate();
	// A tooling read-only scope (ac_ui profile op=readonly) lasts one play session at most.
	(void)LayoutProfiles.SetSessionReadOnly(false);
	PushedLayoutGeneration = INDEX_NONE;
	if (PreTickHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnPreTick().Remove(PreTickHandle);
	}
	PreTickHandle.Reset();
	ClearKeyboardClaim(TEXT("window manager shut down"));
	DropKeyboardClaimRequest(TEXT("window manager shut down"));
	if (ClaimFocusChangingHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnFocusChanging().Remove(ClaimFocusChangingHandle);
	}
	ClaimFocusChangingHandle.Reset();
	// A tooling override of contrast or Text Scale, or a session theme overlay, lasts one play
	// session at most.
	AcUiPresentation::ClearSessionOverride();
#if !UE_BUILD_SHIPPING
	AcUiThemeOverlays::ClearSessionOverlay();
#endif
	Bridge.Reset();
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : PresentedPanels)
	{
		if (UAcHudPanel* Panel = Entry.Get())
		{
			Panel->OnNativeVisibilityChanged.RemoveAll(this);
		}
	}
	PresentedPanels.Reset();
	WindowStack.Reset();
	WindowHooks.Reset();
	Docks.Reset();
	bDockDrivingHost = false;
	ClearDockSnapTarget();
	bStackDirty = false;
	ModBandCount = 0;
}

//~ Stacking

void UAcUiWindowManager::HandlePanelVisibilityChanged(ESlateVisibility Visibility,
	TWeakObjectPtr<UAcHudPanel> Panel)
{
	(void)Visibility;
	SyncWindow(Panel.Get());
}

void UAcUiWindowManager::SyncWindow(UAcHudPanel* Panel)
{
	if (Panel == nullptr || !AcWmIsWindowPanel(*Panel))
	{
		return;
	}
	const int32 Index = GetStackIndex(Panel);
	const bool bOpen = AcWmIsWindowOpen(*Panel);
	if (bOpen && Index == INDEX_NONE)
	{
		// Opening brings a window to the front, and a window with nowhere to be yet (or still at a
		// default placement another open window has taken meanwhile) takes the cascade step after
		// the highest an open window holds, below the open windows' title bars. A window docking
		// places (a guest, or a host that docks its guests) takes none: the next pre-tick decides.
		WindowStack.Add(Panel);
		bStackDirty = true;
		if (!QueueDockTransition(*Panel, true))
		{
			PlaceWindowIfUnplaced(*Panel, FindFreeCascadeStep(Panel));
		}
	}
	else if (!bOpen && Index != INDEX_NONE)
	{
		WindowStack.RemoveAt(Index);
		bStackDirty = true;
		QueueDockTransition(*Panel, false);
	}
	if (!bOpen && Panel->WidgetTree != nullptr)
	{
		// A closing window's pending kit confirmations are answered no (each releases its own
		// claim), so a question never waits in a closed window or greets its reopening.
		UAcUiConfirmation::DismissAllIn(*Panel->WidgetTree);
	}
	if (!bOpen && bKeyboardClaimed && ClaimOwner.Get() == Panel)
	{
		// Automatic: a window that closes without releasing its claim keeps focus where it is.
		ClearKeyboardClaim(TEXT("window hidden"));
	}
}

bool UAcUiWindowManager::PruneStack()
{
	// A window taken off the viewport without being hidden first leaves no visibility event.
	return WindowStack.RemoveAll([](const TWeakObjectPtr<UAcHudPanel>& Entry)
	{
		return !Entry.IsValid() || !AcWmIsWindowOpen(*Entry.Get());
	}) > 0;
}

TArray<UAcHudPanel*> UAcUiWindowManager::GetStack() const
{
	TArray<UAcHudPanel*> Stack;
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : WindowStack)
	{
		if (UAcHudPanel* Panel = Entry.Get(); Panel != nullptr && AcWmIsWindowOpen(*Panel))
		{
			Stack.Add(Panel);
		}
	}
	return Stack;
}

bool UAcUiWindowManager::FindGamepadQuestion(FAcGamepadQuestion& Out) const
{
	for (int32 Index = PresentedPanels.Num() - 1; Index >= 0; --Index)
	{
		const UAcHudPanel* Panel = PresentedPanels[Index].Get();
		if (Panel && Panel->IsEffectivelyShown() && Panel->DescribeGamepadQuestion(Out))
		{
			Out.Id = Panel;
			return true;
		}
	}
	return false;
}

int32 UAcUiWindowManager::GetStackIndex(const UAcHudPanel* Panel) const
{
	return Panel == nullptr ? INDEX_NONE : WindowStack.IndexOfByPredicate(
		[Panel](const TWeakObjectPtr<UAcHudPanel>& Entry) { return Entry.Get() == Panel; });
}

UAcHudPanel* UAcUiWindowManager::FindStackedWindow(FName Id) const
{
	for (const TWeakObjectPtr<UAcHudPanel>& Entry : WindowStack)
	{
		UAcHudPanel* Panel = Entry.Get();
		if (Panel != nullptr && Panel->GetHudPanelId() == Id && AcWmIsWindowOpen(*Panel))
		{
			return Panel;
		}
	}
	return nullptr;
}

void UAcUiWindowManager::MoveToTop(UAcHudPanel& Panel)
{
	TArray<UAcHudPanel*> Group;
	if (FindDockGroup(Panel, Group))
	{
		Docks.FindChecked(Group[0]->GetHudPanelId()).bHostInFront = false;
		// A docked group comes up together (ADR 0046 P3): the host, its other guests in their order,
		// and a guest that was pressed or activated last. One already on top stays as it is.
		if (Group[0] != &Panel)
		{
			Group.Remove(&Panel);
			Group.Add(&Panel);
		}
		const int32 First = WindowStack.Num() - Group.Num();
		bool bOnTop = First >= 0;
		for (int32 Offset = 0; bOnTop && Offset < Group.Num(); ++Offset)
		{
			bOnTop = WindowStack[First + Offset].Get() == Group[Offset];
		}
		if (!bOnTop)
		{
			WindowStack.RemoveAll([&Group](const TWeakObjectPtr<UAcHudPanel>& Entry) { return Group.Contains(Entry.Get()); });
			for (UAcHudPanel* Member : Group)
			{
				WindowStack.Add(Member);
			}
			bStackDirty = true;
		}
		return;
	}
	const int32 Index = GetStackIndex(&Panel);
	if (Index == INDEX_NONE || Index == WindowStack.Num() - 1)
	{
		return;
	}
	WindowStack.RemoveAt(Index);
	WindowStack.Add(&Panel);
	bStackDirty = true;
}

EAcUiActivateResult UAcUiWindowManager::Activate(FName Id)
{
	UAcHudPanel* Panel = FindStackedWindow(Id);
	if (Panel == nullptr)
	{
		return EAcUiActivateResult::NotOpen;
	}
	// Like a click: a window ShowHUD hides cannot be raised.
	if (!Panel->IsEffectivelyShown())
	{
		return EAcUiActivateResult::NotShown;
	}
	MoveToTop(*Panel);
	return EAcUiActivateResult::Activated;
}

EAcUiActivateResult UAcUiWindowManager::BringForward(FName Id)
{
	const EAcUiActivateResult Result = Activate(Id);
	if (FAcUiDockRuntime* Dock = Result == EAcUiActivateResult::Activated ? Docks.Find(Id) : nullptr)
	{
		// The next pre-tick puts it there (ApplyDockHost).
		Dock->bHostInFront = Dock->bGrouped;
	}
	return Result;
}

bool UAcUiWindowManager::ShouldRaiseOnPress(int32 StackIndex, int32 StackCount,
	bool bEffectivelyShown, bool bOnWindow)
{
	return StackIndex != INDEX_NONE && StackIndex < StackCount - 1 && bEffectivelyShown && bOnWindow;
}

void UAcUiWindowManager::NotifyPointerDown(UAcHudPanel& Panel, const FVector2D& ScreenPosition)
{
	NoteKeyboardClaimPress(Panel);
	const int32 Index = GetStackIndex(&Panel);
	if (!ShouldRaiseOnPress(Index, WindowStack.Num(), true, true))
	{
		return;
	}
	// Only a press on the window itself: its frame, or its drag grip just outside the frame.
	const bool bOnWindow = (Panel.HudLayoutRoot != nullptr &&
		Panel.HudLayoutRoot->GetCachedGeometry().IsUnderLocation(ScreenPosition)) ||
		Panel.IsDragHandleHit(ScreenPosition);
	if (!ShouldRaiseOnPress(Index, WindowStack.Num(), Panel.IsEffectivelyShown(), bOnWindow))
	{
		return;
	}
	MoveToTop(Panel);
	UE_LOG(LogAcUi, Verbose, TEXT("Window %s raised by a press"), *Panel.GetHudPanelId().ToString());
	// Inside the press, so the release and any drag already see the new order. The press's own
	// widget path was resolved before this, and a captor is re-resolved by widget, not by z.
	ApplyStack();
}

int32 UAcUiWindowManager::ApplyStack()
{
	PruneStack();
	bStackDirty = false;
	int32 Moved = 0;
	for (int32 Index = 0; Index < WindowStack.Num(); ++Index)
	{
		UAcHudPanel* Panel = WindowStack[Index].Get();
		const int32 Z = AcUiZBands::WindowZ(Index);
		if (Panel == nullptr ||
			(Panel->NormalViewportZOrder == Z && Panel->LayoutEditViewportZOrder == Z))
		{
			continue;
		}
		// ConfigureHudViewportZOrders -> ApplyHudViewportZOrder -> RestackViewportHost: the
		// panel's host slot changes z in place; it is never removed and re-added.
		Panel->ConfigureHudViewportZOrders(Z, Z);
		++Moved;
	}
	return Moved;
}

void UAcUiWindowManager::HandleSlatePreTick(float DeltaTime)
{
	(void)DeltaTime;
	ValidateKeyboardClaim();
	if (PruneStack())
	{
		bStackDirty = true;
	}
	// A prompt refused while the player typed takes the keyboard once they stop; never from
	// inside a focus change, so it cannot abort the player's own.
	RetryKeyboardClaimRequest();
	// Docking, outside any visibility delegate: a host opens or closes for its guests, and each
	// docked group is ordered together before the restack.
	ApplyDocking();
	if (bStackDirty)
	{
		ApplyStack();
	}
}

//~ Window hooks

bool UAcUiWindowManager::CloseWindow(UAcHudPanel& Panel, FAcUiControlOutcome& OutOutcome)
{
	const FAcUiWindowHooks* Hooks = FindWindowHooks(Panel.GetHudPanelId());
	if (Hooks != nullptr && Hooks->Close)
	{
		return Hooks->Close(OutOutcome);
	}
	if (AcWmIsFramedModWindow(Panel))
	{
		// A mod window's default close; SyncWindow takes it out of the stack.
		Panel.SetVisibility(ESlateVisibility::Collapsed);
		OutOutcome.Via = TEXT("UAcHudPanel::SetVisibility(Collapsed)");
		return true;
	}
	return false;
}

void UAcUiWindowManager::RegisterWindowHooks(FName Id, FAcUiWindowHooks Hooks)
{
	// A window, or a HUD panel the registry lets a control reach (the Edit HUD toolbar, ADR 0046 P5-1).
	const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
	UE_CLOG(!AcWmIsWindowId(Id) && !(Descriptor != nullptr && Descriptor->Tier == EAcUiTier::Hud &&
		Descriptor->Control != EAcUiPanelControl::ReadOnly), LogAcUi, Warning,
		TEXT("Window hooks registered for %s, which is not a registered window"), *Id.ToString());
	WindowHooks.Add(Id, MoveTemp(Hooks));
}

const FAcUiWindowHooks* UAcUiWindowManager::FindWindowHooks(FName Id) const
{
	return WindowHooks.Find(Id);
}

bool UAcUiWindowManager::RunWindowHook(FName Id, EAcUiControlDecision Decision, int32 Tab,
	FAcUiControlOutcome& Outcome)
{
	const FAcUiWindowHooks* Hooks = FindWindowHooks(Id);
	if (Hooks == nullptr)
	{
		return false;
	}
	switch (Decision)
	{
	case EAcUiControlDecision::CallOpen:
	case EAcUiControlDecision::CallShowTab:
	{
		const int32 OpenTab = Decision == EAcUiControlDecision::CallShowTab ? Tab : INDEX_NONE;
		if (!Hooks->Open || (Decision == EAcUiControlDecision::CallShowTab && Tab == INDEX_NONE) ||
			!Hooks->Open(OpenTab, Outcome))
		{
			return false;
		}
		// Opening brings a window to the front, also when it was already open (a newly
		// opened one joined the stack on top already). The pre-tick applies the z.
		if (UAcHudPanel* Panel = FindStackedWindow(Id))
		{
			MoveToTop(*Panel);
		}
		return true;
	}
	case EAcUiControlDecision::CallClose:
		return Hooks->Close && Hooks->Close(Outcome);
	case EAcUiControlDecision::CallToggle:
		return Hooks->Toggle && Hooks->Toggle(Outcome);
	case EAcUiControlDecision::None:
		break;
	}
	return false;
}
