#include "AcTeleportGate.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTeleportGatePortalVisualMath.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"

/** The logout tunnel clears over the character's scene this fast, the most of it one slow frame may pass. */
static constexpr float RosterFadeSeconds = 0.6f;
static constexpr float LongestFadeStepSeconds = 0.1f;
/** The least of portal space on the way back; past it, it clears as soon as the character stands there. */
static constexpr double ShortestRosterTunnelSeconds = 0.45;

void UAcTeleportGate::TrackWorldExit(const FAcFrameContextV2& Ctx, const FAcTeleportState& Teleport)
{
	if (Ctx.bInWorld)
	{
		bObservedWorldSession = true;
		return;
	}
	if (!bObservedWorldSession || bWorldExitConfirmed)
	{
		return;
	}
	// The object walk can briefly lose the player during login. Require the authoritative
	// roster before manufacturing a transition for an entirely missed native warp.
	FAcBridgeReader* Reader = Subsystem ? Subsystem->GetReader() : nullptr;
	FAcPreWorldSnapshotState Snapshot{};
	uint32 SnapshotSequence = 0;
	const bool bReturning = IsNativeReturningToRoster() ||
		(Reader && !Reader->IsNative() && Reader->ReadPreWorld(SnapshotSequence, Snapshot) &&
			IsWorldExitSnapshot(Snapshot));
	if (!bReturning)
	{
		return;
	}
	if (!bHolding || !bWorldExitHold)
	{
		BeginTransitionHold(Ctx.World, Ctx, Teleport, false, false, false, true, false);
	}
	ConfirmWorldExit(FPlatformTime::Seconds());
}

bool UAcTeleportGate::IsNativeReturningToRoster() const
{
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	const FAcNativeSessionUpdate* Update = Lobby && Lobby->IsNativeBackend() ? Lobby->GetNativeUpdate() : nullptr;
	return Update && (Update->Phase == EAcNativeSessionPhase::ReturningToCharacterList ||
		Update->Phase == EAcNativeSessionPhase::CharacterList);
}

bool UAcTeleportGate::ReleaseAbandonedWorldExit(const FAcFrameContextV2& Ctx)
{
	// OnBridgeLost comes once for each world left. A world let go of early (HasLeftWorld) has had it before the server
	// confirmed, so the session's own end has to be seen here (#10667).
	const UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (Ctx.bInWorld || !bHolding || !bWorldExitHold || !Lobby || !Lobby->IsNativeBackend() || Lobby->GetNativeUpdate())
	{
		return false;
	}
	UE_LOG(LogAcTeleport, Log, TEXT("[teleport] session ended during the logout -> lobby"));
	bObservedWorldSession = false;
	AbandonHold();
	return true;
}

void UAcTeleportGate::AbandonHold()
{
	// Never leave the screen black. (No FOV to release: the exit warp is a material param and DespawnPortal tears down the
	// composite + blendable that carry it.)
	if (bHolding && Subsystem)
	{
		if (APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(Subsystem->GetWorld(), 0))
		{
			Camera->SetManualCameraFade(0.0f, FLinearColor::Black, false);
		}
	}
	DespawnPortal();
	ResetState();
}

bool UAcTeleportGate::IsWorldExitSnapshot(const FAcPreWorldSnapshotState& Snapshot)
{
	if (!Snapshot.bValid || !Snapshot.bComplete || Snapshot.bStale)
	{
		return false;
	}
	if (Snapshot.Mode == AC_PREWORLD_MODE_CHARACTER_LIST)
	{
		return true;
	}
	if (!bWorldExitHold && Snapshot.Mode != AC_PREWORLD_MODE_IN_WORLD)
	{
		// An error/other pre-world screen is not a logout into the roster. Release the
		// first-frame guard so its status and recovery controls remain available.
		bObservedWorldSession = false;
	}
	return false;
}

void UAcTeleportGate::ConfirmWorldExit(double Now)
{
	if (!bWorldExitConfirmed)
	{
		// Confirmed again on every tick out of the world: the character's time to be dressed counts from the first.
		RosterWaitStartSeconds = Now;
	}
	bWorldExitConfirmed = true;
	if (!bWorldExitPortalPhase)
	{
		// The mirrored world is being destroyed. Cut to the isolated tunnel now and give
		// its opening a full duration, even if the native arc vanished between UE ticks.
		bWorldExitPortalPhase = true;
		WorldExitPortalStartSeconds = Now;
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] logout confirmed -> portal opening"));
	}
}

bool UAcTeleportGate::AdvanceWorldExitVisual(UWorld* World, double Now)
{
	const double Elapsed = Now - HoldStartSeconds;
	if (!bWorldExitPortalPhase && Elapsed >= AcTeleportGatePortalPrivate::kInboundCollapseSeconds)
	{
		bWorldExitPortalPhase = true;
		WorldExitPortalStartSeconds = Now;
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] logout world/portal cut -> fixed portal opening"));
	}
	const double PortalElapsed = Now - WorldExitPortalStartSeconds;
	const float Progress = FMath::Clamp(static_cast<float>(bWorldExitPortalPhase
		? PortalElapsed / AcTeleportGatePortalPrivate::kInboundRevealSeconds
		: Elapsed / AcTeleportGatePortalPrivate::kInboundCollapseSeconds), 0.0f, 1.0f);
	const float Warp = bWorldExitPortalPhase
		? 1.0f - FMath::SmoothStep(0.0f, 1.0f, Progress)
		: FMath::SmoothStep(0.0f, 1.0f, Progress);
	if (RosterFade > 0.0f && bPortalActive)
	{
		// The world is left and the character stands behind this: portal space only has to clear.
		RosterFade += static_cast<float>(FMath::Min(World ? World->GetDeltaSeconds() : 0.0f, LongestFadeStepSeconds)) /
			RosterFadeSeconds;
		UpdatePortal(World, 1.0f - GetRosterShare(), Warp);
		if (RosterFade < 1.0f)
		{
			return false;
		}
	}
	else if (bPortalActive)
	{
		UpdatePortal(World, bWorldExitPortalPhase ? 1.0f : 0.0f, Warp);
	}
	else
	{
		StartHoldFade(World);
	}
	if (bWorldExitPortalPhase && NativeWorldExitEpoch && !bReadySent && !bWorldExitConfirmed)
	{
		if (UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>())
		{
			bReadySent = Lobby->RequestNativeLogoffCovered(NativeWorldExitEpoch);
		}
	}
	const bool bOntoRoster = RosterFade > 0.0f || (bPortalActive && CanOpenOntoRoster());
	if (bWorldExitConfirmed && bWorldExitPortalPhase && PortalElapsed >=
		(bOntoRoster ? ShortestRosterTunnelSeconds : AcTeleportGatePortalPrivate::kInboundRevealSeconds))
	{
		if (RosterFade <= 0.0f && WaitsForCharacterScene(Now))
		{
			return false;
		}
		bObservedWorldSession = false;
		if (RosterFade <= 0.0f && bOntoRoster)
		{
			// The list may mount from its next tick on; the tunnel clears over the scene under it.
			RosterFade = UE_SMALL_NUMBER;
			UE_LOG(LogAcTeleport, Log, TEXT("[teleport] logout opens onto the character after %.0f ms in portal space"),
				PortalElapsed * 1000.0);
			return false;
		}
		RosterFade = 0.0f;
		bHolding = false;
		bWorldExitHold = false;
		NativeWorldExitEpoch = 0;
		bHaveLastLandblock = false;
		bSeqInit = false;
		bWarpStateInit = false;
		if (World)
		{
			if (APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(World, 0))
			{
				Camera->SetManualCameraFade(0.0f, FLinearColor::Black, false);
			}
		}
		// PreWorld ticks before us. Keep this last portal frame until it has installed
		// the roster next tick; TickDebugHold then removes the now-idle capture.
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] logout visual complete -> character select"));
		return true;
	}
	// A cancelled native arc must not leave an opaque tunnel over a playable world.
	// Confirmation normally arrives within seconds; actual bridge loss tears down immediately.
	if (!bWorldExitConfirmed && !NativeWorldExitEpoch && Elapsed >= 8.0)
	{
		DespawnPortal();
		RevealFade(World);
		bHolding = false;
		bWorldExitHold = false;
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] logout unconfirmed -> world restored"));
		return true;
	}
	return false;
}
