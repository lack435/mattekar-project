// The hand-over between portal space and the character screens built around the character (#9476): portal space comes up
// over the scene's last frame on the way in, and clears over the scene on the way back. Remastered portal space has its
// own way to take the player, the snatch on its first opaque frames, and it takes them from the scene as from anywhere.
// With ac.CharacterScreens 0 only this acts: the tunnel's pipelines are asked for ahead and the entering screen covers its
// first draw (#9566), and the world left goes a slice at a time (HidesWorldLeft, #9567).

#include "AcTeleportGate.h"

#include "AcAssetLibrary.h"
#include "AcBridgeSubsystem.h"
#include "AcCharacterSceneDomain.h"
#include "AcCharacterScreens.h"
#include "AcLegacyViewDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcNotificationsDomain.h"
#include "AcPortalRig.h"
#include "AcPreWorldDomain.h"
#include "AcTeleportGatePortalVisualMath.h"
#include "AcUiModel.h"
#include "Components/StaticMeshComponent.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/App.h"
#include "ac_bridge_protocol.h"

static constexpr float EntryFadeSeconds = 0.7f;
/** The scene's last picture stands in for a tunnel the engine cannot draw yet this long, instead of black. */
static constexpr double LongestTunnelWaitSeconds = 2.0;
/** The HUD comes in with the world. */
static constexpr float HudFadeSeconds = 0.5f;
/** The most of a fade one frame may pass: the world's first frames are slow ones. */
static constexpr float LongestHandOverStepSeconds = 0.05f;
/** Portal space says that it is still loading after this long. Until then its own motion shows that the game is alive. */
static constexpr double StillLoadingSeconds = 20.0;
static constexpr double SettledVitalsSeconds = 0.5;
/** The longest the logout tunnel runs on, once the server has let the character go, for them to be dressed. */
static constexpr double LongestRosterWaitSeconds = 3.0;

void UAcTeleportGate::BeginSceneHandOver(bool bWorldEntry, bool bWorldExit)
{
	RosterFade = 0.0f;
	RosterWaitStartSeconds = 0.0;
	bEntryAhead = false;
	bTunnelStands = false;
	// A teleport begun during the way in goes on with it, and has said so already.
	bSaidStillLoading = bSaidStillLoading && bHudWaits && !bWorldEntry;
	UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	if (bWorldExit || (bWorldEntry && !AcCharacterScreens::IsEnabled()))
	{
		EndSceneHandOver();
		bHudLeaves = bWorldExit && AcCharacterScreens::IsEnabled();
		return;
	}
	// A teleport begun during the way in (the server's own first one) goes on with it.
	if (bWorldEntry)
	{
		bHudWaits = true;
		HudShare = 0.0f;
		HudWaitHealth = -1;
		EntryFade = 0.0f;
		EntryPullSeconds = 0.0;
		bEntryFades = bPortalActive && Scene && Scene->CoversEntry();
	}
	else if (!bHudWaits)
	{
		EntryFade = 0.0f;
	}
	if (Scene && !bEntryFades)
	{
		Scene->EndEntryCover();
	}
}

float UAcTeleportGate::AdvanceEntryFade(float DeltaSeconds)
{
	if (!bEntryFades)
	{
		if (!bTunnelStands) { IsTunnelDrawn(); }
		return 1.0f;
	}
	UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	if (bPortalTunnelAuthored)
	{
		using namespace AcTeleportGatePortalPrivate;
		const double Now = FPlatformTime::Seconds();
		if (Now - HoldStartSeconds < LongestTunnelWaitSeconds && !IsTunnelDrawn())
		{
			return 0.0f;
		}
		// The snatch takes the scene first: it is drawn in to the snatch's peak, where the tunnel opens out of it.
		if (EntryPullSeconds < kPortalEntryPeakSeconds)
		{
			const FPortalEntryVisual Pull = EvaluatePortalEntryVisual(true, EntryPullSeconds, GetPortalEntryStrength());
			if (Scene)
			{
				Scene->PullEntryCover(Pull.Warp, Pull.Motion);
			}
			// A slow frame still leaves the scene seen on its way in.
			EntryPullSeconds += FMath::Min(static_cast<double>(DeltaSeconds), 0.5 * kPortalEntryPeakSeconds);
			return 0.0f;
		}
		PortalFirstVisibleSeconds = Now - kPortalEntryPeakSeconds;
	}
	else
	{
		EntryFade += FMath::Min(DeltaSeconds, LongestHandOverStepSeconds) / EntryFadeSeconds;
		if (EntryFade < 1.0f)
		{
			return FMath::SmoothStep(0.0f, 1.0f, EntryFade);
		}
	}
	bEntryFades = false;
	if (Scene)
	{
		Scene->EndEntryCover();
	}
	return 1.0f;
}

bool UAcTeleportGate::IsTunnelDrawn()
{
	const AAcPortalRig* Rig = PortalRig.Get();
	const auto IsMissing = [](const UStaticMeshComponent* Part)
	{
		return Part && Part->GetStaticMesh() && Part->IsVisible() && !Part->SceneProxy;
	};
	if (Rig && FApp::CanEverRender() && (IsMissing(Rig->Tunnel) || IsMissing(Rig->Backdrop)))
	{
		return false;
	}
	// The capture has them from its next frame on.
	const bool bDrawn = bTunnelStands;
	bTunnelStands = true;
	return bDrawn;
}

void UAcTeleportGate::ReadyEntryPipelines()
{
	if (bEntryPipelinesAsked || !Assets || !FApp::CanEverRender())
	{
		return;
	}
	bool bAuthored = false;
	UStaticMesh* Tunnel = Assets->GetPortalTunnelMesh(bAuthored);
	if (!Tunnel)
	{
		return;
	}
	bEntryPipelinesAsked = true;
	// The rig's own parts, never in a world: they ask the engine for exactly what the rig will draw with.
	const AAcPortalRig* Rig = GetDefault<AAcPortalRig>();
	const auto Ask = [this](UStaticMeshComponent* Part, UStaticMesh* Mesh, UMaterialInterface* Material)
	{
		UStaticMeshComponent* Copy = Mesh ? NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient, Part) : nullptr;
		if (Copy)
		{
			Copy->SetStaticMesh(Mesh);
			if (Material)
			{
				Copy->SetMaterial(0, Material);
			}
			Copy->PrecachePSOs();
		}
	};
	Ask(Rig->Tunnel, Tunnel, nullptr);
	UMaterialInterface* Sky = bAuthored ? Assets->MakePortalSkyMID(this) : nullptr;
	Ask(Rig->Backdrop, Assets->GetPortalBackdropMesh(), Sky ? Sky : Assets->MakePortalBackdropMID(this));
}

bool UAcTeleportGate::AwaitsFirstTunnel() const
{
	if (AcCharacterScreens::IsEnabled() || !DrawsRemasteredView())
	{
		return false;
	}
	// The hold begins later in the world's first frame than the entering screen would go. A teleport begun meanwhile (the
	// server's own first one) goes on with it.
	return bHolding ? !bWorldExitHold && bPortalActive && !bTunnelStands &&
		FPlatformTime::Seconds() - HoldStartSeconds < LongestTunnelWaitSeconds : !bObservedWorldSession;
}

bool UAcTeleportGate::ShowsArrival(double NowSeconds) const
{
	if (!bHolding || bRevealing || bVisualCompleteAwaitingRelease)
	{
		return true;
	}
	const AcTeleportGatePortalPrivate::FInboundExitVisual Exit = AcTeleportGatePortalPrivate::EvaluateInboundExitVisual(
		bInboundExitPlaying, NowSeconds - InboundExitStartSeconds, bPortalTunnelAuthored);
	return Exit.Rupture >= 1.0f || Exit.Alpha <= 0.0f;
}

void UAcTeleportGate::SayStillLoading(double NowSeconds)
{
	// Portal space opens only onto a place that has loaded.
	const bool bLoading = bHolding && !bWorldExitHold && !bInboundExitPlaying && !ShowsArrival(NowSeconds);
	const bool bSay = bLoading && !bSaidStillLoading && GetHoldSeconds(NowSeconds) > StillLoadingSeconds;
	const bool bTakeBack = !bLoading && bShowsStillLoading;
	if (!bSay && !bTakeBack)
	{
		return;
	}
	bSaidStillLoading |= bSay;
	bShowsStillLoading = bSay;
	if (UAcNotificationsDomain* Notices = Subsystem ? Subsystem->GetDomain<UAcNotificationsDomain>() : nullptr)
	{
		const FText Line = NSLOCTEXT("MattekarPreWorld", "StillLoadingWorld", "Still loading the world around you...");
		if (bSay)
		{
			Notices->Post(Line);
		}
		else
		{
			Notices->Withdraw(Line);
		}
	}
}

void UAcTeleportGate::TickHudShare(bool bInWorld, float DeltaSeconds)
{
	SayStillLoading(FPlatformTime::Seconds());
	if (!bInWorld)
	{
		ReadyEntryPipelines();
	}
	if (!AcCharacterScreens::IsEnabled())
	{
		// Switched off on the way: everything is back at once.
		bEntryAhead = false;
		if (bHudWaits || bHudLeaves || bEntryFades)
		{
			EndSceneHandOver();
		}
		return;
	}
	const float Step = FMath::Min(DeltaSeconds, LongestHandOverStepSeconds) / HudFadeSeconds;
	const UAcPreWorldDomain* PreWorld = Subsystem && !bInWorld ? Subsystem->GetPreWorldDomain() : nullptr;
	bEntryAhead = PreWorld && PreWorld->IsEntering();
	if (bHudLeaves)
	{
		// One called off gives it back.
		bHudLeaves = bHolding && bWorldExitHold;
		HudShare = !bHudLeaves ? 1.0f : bWorldExitPortalPhase ? FMath::Max(0.0f, HudShare - Step) : HudShare;
		return;
	}
	if (!bHudWaits)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const UAcUiModel* Model = Subsystem ? Subsystem->GetUiModel() : nullptr;
	if (Model && Model->GetVitals().bValid)
	{
		const int32 Health = Model->GetVitals().HealthCurrent;
		// The first moments may still read the last character's.
		if (Health < HudWaitHealth && GetHoldSeconds(Now) > SettledVitalsSeconds)
		{
			// Something is attacking: every control, now.
			bHudWaits = false;
			HudShare = 1.0f;
			return;
		}
		HudWaitHealth = Health;
	}
	if (ShowsArrival(Now))
	{
		HudShare = FMath::Min(1.0f, HudShare + Step);
		bHudWaits = HudShare < 1.0f;
	}
}

void UAcTeleportGate::EndSceneHandOver()
{
	bHudWaits = bHudLeaves = false;
	HudShare = 1.0f;
	bEntryFades = false;
	EntryFade = RosterFade = 0.0f;
	RosterWaitStartSeconds = 0.0;
	if (UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr)
	{
		Scene->EndEntryCover();
	}
}

bool UAcTeleportGate::WaitsForCharacterScene(double NowSeconds) const
{
	const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	return Scene && Scene->IsComing() && IsNativeReturningToRoster() &&
		NowSeconds - RosterWaitStartSeconds < LongestRosterWaitSeconds;
}

bool UAcTeleportGate::HasLeftWorld() const
{
	return bHolding && bWorldExitHold && bWorldExitPortalPhase && NativeWorldExitEpoch && bReadySent && bPortalActive &&
		HudShare <= 0.0f && LetsWorldGoEarly();
}

bool UAcTeleportGate::HidesWorldLeft() const
{
	if (HasLeftWorld())
	{
		return true;
	}
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const FAcNativeSessionUpdate* Session = Lobby && Lobby->IsNativeBackend() ? Lobby->GetNativeUpdate() : nullptr;
	if (!Session || !DrawsRemasteredView())
	{
		return false;
	}
	const bool bReturning = IsNativeReturningToRoster();
	// The list built around the character shows a scene, and so whatever of the world still stands: there only the tunnel hides it.
	return AcCharacterScreens::IsEnabled()
		? bReturning && bHolding && bWorldExitHold && bPortalActive && !IsOpeningOntoRoster()
		: bReturning || Session->Phase == EAcNativeSessionPhase::Entering;
}

bool UAcTeleportGate::DrawsRemasteredView() const
{
	const UAcLegacyViewDomain* Legacy = Subsystem ? Subsystem->GetDomain<UAcLegacyViewDomain>() : nullptr;
	return !Legacy || Legacy->GetMode() == EAcLegacyViewMode::Remastered;
}

bool UAcTeleportGate::LetsWorldGoEarly() const
{
	return AcCharacterScreens::IsEnabled() && DrawsRemasteredView();
}

void UAcTeleportGate::DropWorldLeft(AcBridgeFrame& Frame)
{
	// Once gone, the world stays gone however soon the tunnel clears, until the source's own last frame in it has passed.
	// A log-off called off is back in the world, and gets it back, as one with the screens switched off meanwhile does.
	bDropsWorld = (Frame.header.flags & AC_FRAME_IN_WORLD) != 0 &&
		(HasLeftWorld() || (bDropsWorld && IsNativeReturningToRoster() && LetsWorldGoEarly()));
	if (bDropsWorld)
	{
		Frame.header.flags &= ~AC_FRAME_IN_WORLD;
	}
}

bool UAcTeleportGate::CanOpenOntoRoster() const
{
	const UAcCharacterSceneDomain* Scene = Subsystem ? Subsystem->GetDomain<UAcCharacterSceneDomain>() : nullptr;
	return AcCharacterScreens::IsEnabled() && Scene && Scene->DrawsView() && Scene->IsReady();
}
