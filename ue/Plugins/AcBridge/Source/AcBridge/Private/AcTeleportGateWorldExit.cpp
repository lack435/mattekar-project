#include "AcTeleportGate.h"
#include "AcBridgeLog.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTeleportGatePortalVisualMath.h"
#include "Camera/PlayerCameraManager.h"
#include "Kismet/GameplayStatics.h"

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
	if (bPortalActive)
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
	if (bWorldExitConfirmed && bWorldExitPortalPhase
		&& PortalElapsed >= AcTeleportGatePortalPrivate::kInboundRevealSeconds)
	{
		bObservedWorldSession = false;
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
