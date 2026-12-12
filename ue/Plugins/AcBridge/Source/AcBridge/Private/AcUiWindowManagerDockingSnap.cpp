#include "AcUiWindowManager.h"

#include "AcBridgeLog.h"
#include "AcHudPanel.h"
#include "AcUiPanelRegistry.h"
#include "Kit/AcUiWindowFrame.h"

// ADR 0046 P3-17b: detach and re-dock, by one rule: a contextual window is in reach of its host's edge
// (the edge the ladder would dock it on) while its near edge is within DockReach of it and the two
// overlap along it. A docked window's title drag holds while the frame would still be in reach (it stays
// docked, a slide along the edge included, and a release there changes nothing); pulled out of reach it
// is the player's and follows the pointer, and its release saves its place with `detached`. Dragged back
// in reach, the host's edge is highlighted, and a release there re-docks it at its docked place: its
// entry keeps only its size. Nothing docking computes is written.

namespace AcUiDockingSnap
{
	FName DockHostOf(FName Id)
	{
		const FAcUiPanelDescriptor* Descriptor = AcUiPanels::FindDescriptor(Id);
		return Descriptor != nullptr && !Descriptor->DockEdges.IsEmpty() ? Descriptor->DockHost : NAME_None;
	}

	bool IsOpen(const UAcHudPanel* Panel)
	{
		return Panel != nullptr && Panel->IsInViewport() && Panel->IsVisible();
	}

	/** Span [From, To] clamped to [0, Length]. */
	void ClampSpan(double From, double To, double Length, float& OutFrom, float& OutTo)
	{
		OutFrom = static_cast<float>(FMath::Clamp(From, 0.0, Length));
		OutTo = static_cast<float>(FMath::Clamp(To, 0.0, Length));
	}
}

bool UAcUiWindowManager::FindDockSnap(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas,
	FAcUiDockSnap& OutSnap) const
{
	using namespace AcUiDockingSnap;
	OutSnap = FAcUiDockSnap();
	if (!IsDockingEnabled())
	{
		// Window Docking off: a drag never docks (no hold, no highlighted edge, no re-dock on release).
		return false;
	}
	const FName Id = Guest.GetHudPanelId();
	const FName HostId = DockHostOf(Id);
	const FAcUiDockRuntime* Dock = HostId.IsNone() ? nullptr : Docks.Find(HostId);
	const UAcHudPanel* Host = HostId.IsNone() ? nullptr : FindPresentedPanel(HostId);
	if (Dock == nullptr || !IsOpen(Host) || !IsOpen(&Guest) || !Dock->State.bHostOpen || Dock->State.bGuestsHeldUndocked ||
		!Dock->State.Guests.Contains(Id) || Canvas.X <= 1.0 || Canvas.Y <= 1.0 || !Frame.bIsValid)
	{
		return false;
	}
	// Where the ladder would put it with the host's other guests: only an edge a dock succeeds on counts.
	FAcUiDockInputs Inputs = MakeDockInputs(BuildDockGroupFacts(HostId, *Dock, Dock->State, &Guest), Canvas);
	Inputs.bQuiet = true;
	const FAcUiDockedLayout Layout = ComputeDockedLayout(Inputs);
	const FAcUiDockedWindow* Window = Layout.Guests.FindByPredicate(
		[Id](const FAcUiDockedWindow& Candidate) { return Candidate.Id == Id; });
	if (Window == nullptr || !Window->IsDocked())
	{
		return false;
	}
	// The host's edge as the player sees it: its frame now, else where the layout puts it.
	FBox2D HostRect = Layout.HostRect;
	FBox2D Live;
	if (Host->GetFrameCanvasRect(Live))
	{
		HostRect = Live;
	}
	// In reach of the host's edge the ladder docks it on, the host as it is now: its near edge within
	// DockReach of that edge (either side of it), and the two overlapping along the edge by at least
	// DockMinOverlap of the narrower of them. However the player lines it up there, it docks at its
	// docked place; a slide along the edge stays in reach, a pull away from it leaves.
	const FVector2D HostSize = HostRect.GetSize();
	const FVector2D FrameSize = Frame.GetSize();
	double Gap = 0.0;
	double Overlap = 0.0;
	double Narrower = 0.0;
	if (Window->Edge == EAcUiDockEdge::Below)
	{
		Gap = FMath::Abs(Frame.Min.Y - HostRect.Max.Y);
		Overlap = FMath::Min(Frame.Max.X, HostRect.Max.X) - FMath::Max(Frame.Min.X, HostRect.Min.X);
		Narrower = FMath::Min(FrameSize.X, HostSize.X);
		ClampSpan(Window->Rect.Min.X - Layout.HostRect.Min.X, Window->Rect.Max.X - Layout.HostRect.Min.X, HostSize.X,
			OutSnap.SeamFrom, OutSnap.SeamTo);
	}
	else
	{
		Gap = FMath::Abs(Frame.Max.X - HostRect.Min.X);
		Overlap = FMath::Min(Frame.Max.Y, HostRect.Max.Y) - FMath::Max(Frame.Min.Y, HostRect.Min.Y);
		Narrower = FMath::Min(FrameSize.Y, HostSize.Y);
		ClampSpan(Window->Rect.Min.Y - Layout.HostRect.Min.Y, Window->Rect.Max.Y - Layout.HostRect.Min.Y, HostSize.Y,
			OutSnap.SeamFrom, OutSnap.SeamTo);
	}
	if (Gap > DockReach || Overlap < Narrower * DockMinOverlap || OutSnap.SeamTo <= OutSnap.SeamFrom)
	{
		OutSnap = FAcUiDockSnap();
		return false;
	}
	OutSnap.Host = HostId;
	OutSnap.Edge = Window->Edge;
	OutSnap.GuestRect = Window->Rect;
	return true;
}

bool UAcUiWindowManager::UpdateDockSnapTarget(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas)
{
	FAcUiDockSnap Snap;
	UAcUiWindowFrame* HostFrame = nullptr;
	if (FindDockSnap(Guest, Frame, Canvas, Snap))
	{
		const UAcHudPanel* Host = FindPresentedPanel(Snap.Host);
		HostFrame = Host != nullptr ? Host->GetWindowFrame() : nullptr;
	}
	if (DockSnapFrame.Get() != HostFrame)
	{
		ClearDockSnapTarget();
	}
	if (HostFrame == nullptr)
	{
		return false;
	}
	FAcUiFrameSeam Target;
	Target.Side = Snap.Edge == EAcUiDockEdge::Below ? EAcUiFrameSide::Bottom : EAcUiFrameSide::Left;
	Target.From = Snap.SeamFrom;
	Target.To = Snap.SeamTo;
	HostFrame->SetDockTarget(Target);
	DockSnapFrame = HostFrame;
	DockSnapGuest = &Guest;
	DockSnapHost = Snap.Host;
	DockSnapEdge = Snap.Edge;
	return true;
}

void UAcUiWindowManager::ClearDockSnapTarget()
{
	if (UAcUiWindowFrame* Frame = DockSnapFrame.Get())
	{
		Frame->ClearDockTarget();
	}
	DockSnapFrame.Reset();
	DockSnapGuest.Reset();
	DockSnapHost = NAME_None;
	DockSnapEdge = EAcUiDockEdge::None;
}

bool UAcUiWindowManager::SnapDockGuest(const UAcHudPanel& Guest, const FBox2D& Frame, const FVector2D& Canvas)
{
	ClearDockSnapTarget();
	FAcUiDockSnap Snap;
	if (!FindDockSnap(Guest, Frame, Canvas, Snap))
	{
		return false;
	}
	const FName Id = Guest.GetHudPanelId();
	UE_LOG(LogAcUi, Log, TEXT("Dock: %s released at %s's edge; it docks again"), *Id.ToString(), *Snap.Host.ToString());
	if (FAcUiToolingLayoutScope::IsActive())
	{
		UE_LOG(LogAcUi, Log, TEXT("Panel %s re-dock not recorded: a tooling op did it for this session only"), *Id.ToString());
		return true;
	}
	// The player's own re-dock: a docked window saves only its size, so its place and `detached` go.
	FVector2D Resizable;
	const FVector2D Size = Guest.GetDockOwnSize();
	const bool bSize = Guest.GetResizableSize(Resizable) && Size.X > 1.0 && Size.Y > 1.0;
	if (!LayoutProfiles.RedockPanel(Id, bSize ? &Size : nullptr, FPlatformTime::Seconds()))
	{
		UE_LOG(LogAcUi, Verbose, TEXT("Panel %s re-dock not recorded: no active layout profile"), *Id.ToString());
	}
	return true;
}
