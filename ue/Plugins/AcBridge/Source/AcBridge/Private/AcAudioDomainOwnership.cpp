// AcAudioDomainOwnership.cpp -- the ADR 0025 REPLAY/EMITTING ownership handshake for UAcAudioDomain,
// split out of AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain
// members, defined out-of-line in their own TU (no behavior change). Covers the cutover state machine
// (DriveOwnership), the AcAudioRequest publisher (IssueModeRequest), the arm-token baseline latch
// (LatchBaseline), the pending-window retain buffer (FlushRetained / DiscardRetained), the reload reset
// (ResetOwnershipKeepLatch), and the ownership read-outs (GetOwnershipStateName /
// IsReplayReadyForOriginalView).

#include "AcAudioDomain.h"

#include "AcBridgeSubsystem.h"   // Subsystem->GetInputWriter()
#include "AcBridgeReaderTypes.h"      // FAcAudioControlState
#include "AcBridgeInputWriter.h" // FAcBridgeInputWriter::WriteAudioRequest()
#include "AcFrameContext.h"
#include "AcBridgeLog.h"

#include "ac_bridge_protocol.h" // AC_AUDIO_* mode + flag constants

// The bridge bumps its ownership generation once per fresh REPLAY drain attempt, SKIPPING 0 on
// wrap (matching the epoch generator). The UE arm token is the EXACT expected next generation --
// not >= G0, which a reject or a stale generation could satisfy (plan cutover section).
static FORCEINLINE uint32 BumpAudioModeGeneration(uint32 G0)
{
	const uint32 Next = G0 + 1u;
	return Next == 0u ? 1u : Next;
}

const TCHAR* UAcAudioDomain::GetOwnershipStateName() const
{
	switch (Ownership)
	{
	case EOwnership::Off:     return TEXT("off");
	case EOwnership::Idle:    return TEXT("idle");
	case EOwnership::Pending: return TEXT("pending");
	case EOwnership::Active:  return TEXT("active");
	case EOwnership::DirectPending: return TEXT("direct_pending");
	case EOwnership::Direct:        return TEXT("direct");
	default:                  return TEXT("?");
	}
}

bool UAcAudioDomain::IsReplayReadyForOriginalView() const
{
	return bAudioReady && Ownership == EOwnership::Active && !bDirectEmissionDesired &&
		PresentationPolicy.GetTarget() == EAcAudioPresentation::Remastered && bHaveControl &&
		RequestedMode == AC_AUDIO_MODE_REPLAY && LastAckedMode == AC_AUDIO_MODE_REPLAY &&
		LastAckedModeGen == OwnedModeGen && LastEpoch != 0u && LastEpoch == SoundEpoch &&
		(LastFlags & (AC_AUDIO_READY_REPLAY | AC_AUDIO_EGRESS_CLEAN)) ==
			(AC_AUDIO_READY_REPLAY | AC_AUDIO_EGRESS_CLEAN) &&
		(LastFlags & (AC_AUDIO_EMITTING | AC_AUDIO_FAULT)) == 0u;
}

void UAcAudioDomain::DiscardRetained(const TCHAR* Why)
{
	// Clear the retain buffer, COUNTING any entries dropped unrendered (rv-708-3 #1). A reload or reset
	// mid-Pending (or a deferred out-of-world ARM followed by teardown) discards retained events that
	// may be client-silent owned audio; folding them into RetainDiscarded keeps the loss auditable
	// rather than silent (a Faithful window that records any is disqualified -- ADR sec 8).
	const int32 Num = RetainBuffer.Num();
	if (Num > 0)
	{
		RetainDiscarded += static_cast<uint64>(Num);
		UE_LOG(LogAcAudio, Warning, TEXT("[audio] discarded %d retained event(s) unrendered (%s)"), Num, Why);
	}
	RetainBuffer.Reset();
}

void UAcAudioDomain::ResetOwnershipKeepLatch(const TCHAR* Why, bool bKeepInterfaceSounds)
{
	// A reload (epoch change) is a genuine client-emitting->suppressed (OFF->ON) boundary: the client
	// came up un-suppressed under a new epoch and briefly emitted again, so the old render baseline is
	// stale and a fresh one must be captured. Drop the baseline + pending state but keep the session
	// latch (and the monotonic OwnedModeGen) so we re-engage cleanly.
	if (bHaveBaseline || (Ownership != EOwnership::Off && Ownership != EOwnership::Idle))
	{
		UE_LOG(LogAcAudio, Log, TEXT("[audio] ownership reset (%s): dropping baseline seq=%u gen=%u epoch=%u"),
			Why, RenderBaselineSeq, RenderGeneration, RenderEpoch);
	}
	bHaveBaseline = false;
	RenderBaselineSeq = 0;
	RenderEpoch = 0;
	RenderGeneration = 0;
	PresentationCutoverFrame = 0u;
	PresentationCutoverEpoch = 0u;
	RequestBaseGen = 0;
	RequestEpoch = 0;
	RequestExpectedControlGen = 0;
	RequestedMode = 0;
	NextRequestSeconds = 0.0;
	bDirectEmissionDesired = false;
	OriginalViewPresentationGeneration = 0u;
	bDirectVoicesCleaned = false;
	DiscardRetained(Why); // count retained events dropped by a reload/epoch-change mid-Pending (rv-708-3 #1)
	StopAllOwnedVoices(bKeepInterfaceSounds); // epoch reload: the soundscape changed -- stop stale voices, reset caps (rv-15572-6 #1)
	bAudioReady = false;
	Ownership = bOwnershipLatched ? EOwnership::Idle : EOwnership::Off;
}

void UAcAudioDomain::DriveNativeOwnership(const FAcFrameContextV2& Ctx)
{
	// #5819: the native backend has no client audio to suppress and no AcAudioControl to hand off through, so
	// Mattekar owns the session's sound outright. Arm once the reader has its cursor in this session's sound ring
	// (the ring's events from then on are rendered), and re-arm on a new session's epoch.
	if (bHaveBaseline && SoundEpoch != RenderEpoch)
	{
		// The tunnel into the new session may already be sounding: which of the two is first varies by a frame.
		ResetOwnershipKeepLatch(TEXT("native_session_epoch"), true);
	}
	// #8949: the native owner is the only voice the session has. Arm on what the registry prewarm settled on, not
	// only on a complete one: a player whose archive lacked one registry wave otherwise heard no sound at all.
	const int32 RegistryWaves = GetRegistryEntryCount();
	const int32 ResidentWaves = CountResidentRegistryWaves();
	// Only the cookless sweep settles later (complete, failed or timed out); a cooked prewarm has settled once its
	// loads land, and a missing registry has nothing to wait for (ResolveSound still tries the runtime route).
	const bool bCooklessPrewarmRunning = IsCooklessPrewarmRunning(bRuntimeSoundCookless, SoundRegistry != nullptr,
		bRegistryPrewarmRequested, bRegistryPrewarmFailed, ResidentWaves, RegistryWaves);
	const bool bAssetsArmable = IsNativeArmable(HasBusGraph(), PendingLoads.Num(), bCooklessPrewarmRunning);
	if (Ownership == EOwnership::Off || Ownership == EOwnership::Idle)
	{
		if (bOwnershipLatched && bAssetsArmable && IsAudioOutputUsable(Ctx) && Ctx.bInWorld &&
			SoundEpoch != 0u && SoundLastSeq != ~0u)
		{
			RenderBaselineSeq = SoundLastSeq;
			RenderEpoch = SoundEpoch;
			RenderGeneration = 0u;
			bHaveBaseline = true;
			Ownership = EOwnership::Active;
			UE_LOG(LogAcAudio, Log, TEXT("[audio] NATIVE ARMED: baseline seq=%u epoch=%u"), RenderBaselineSeq,
				RenderEpoch);
			if (ResidentWaves != RegistryWaves)
			{
				UE_LOG(LogAcAudio, Warning,
					TEXT("[audio] native audio armed with an incomplete sound registry: %d/%d waves resident ")
					TEXT("(archive_ready=%d) -- the sounds whose waves are missing stay silent"),
					ResidentWaves, RegistryWaves, bRuntimeSoundReady ? 1 : 0);
			}
		}
	}
	bAudioReady = Ownership == EOwnership::Active && bAssetsArmable && IsAudioOutputUsable(Ctx);
}

bool UAcAudioDomain::IsCooklessPrewarmRunning(bool bCookless, bool bHasRegistry, bool bRequested, bool bFailed,
	int32 ResidentWaves, int32 RegistryWaves)
{
	return bCookless && bHasRegistry && bRequested && !bFailed && ResidentWaves != RegistryWaves;
}

bool UAcAudioDomain::IsNativeArmable(bool bBusGraph, int32 PendingLoads, bool bCooklessPrewarmRunning)
{
	return bBusGraph && PendingLoads == 0 && !bCooklessPrewarmRunning;
}

void UAcAudioDomain::DriveOwnership(const FAcAudioControlState& Control, const FAcFrameContextV2& Ctx, double Now)
{
	// A reload invalidates both a REPLAY baseline and a direct-emission transaction identity.
	if ((bHaveBaseline && Control.Epoch != RenderEpoch) ||
		(Ownership == EOwnership::Direct && RequestEpoch != 0u && Control.Epoch != RequestEpoch))
	{
		ResetOwnershipKeepLatch(TEXT("reload_epoch"));
	}

	switch (Ownership)
	{
	case EOwnership::Off:
		Ownership = EOwnership::Idle; // latch just took effect; fall through to request this tick
		[[fallthrough]];
	case EOwnership::Idle:
		// Begin taking ownership only in-world (so we do not suppress client audio before there is any
		// world to render), AND only once the ring reader has established its baseline FOR THIS EPOCH
		// (rv-708-1 #2, rv-708-2 #1): SoundLastSeq/SoundEpoch are set by ReadSoundEvents, which runs
		// AFTER this in the tick, so requesting before the reader has a current-epoch cursor would let
		// its first-read baseline advance past an event the bridge armed + emitted before our first
		// drain, dropping owned audio. Requiring SoundEpoch == Control.Epoch (not merely nonzero) also
		// closes the reload case: after ResetOwnershipKeepLatch the cursor still points at the OLD epoch,
		// so we wait for the next drain to re-baseline it to the new epoch before requesting.
		if (!bHaveBaseline && AreRequiredAssetsReady() && IsAudioOutputUsable(Ctx) && Ctx.bInWorld
			&& Control.Epoch != 0u && SoundEpoch == Control.Epoch && SoundLastSeq != ~0u)
		{
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now, TEXT("engage"));
		}
		break;

	case EOwnership::Pending:
	{
		// Epoch changed mid-pending: abort and re-engage from Idle (a fresh boundary).
		if (Control.Epoch != RequestEpoch)
		{
			ResetOwnershipKeepLatch(TEXT("pending_epoch_change"));
			break;
		}
		// A non-sticky rejection of OUR request (stale/consumed mode_gen): retry a fresh mode_gen.
		if (Control.AckedModeGen == OwnedModeGen && Control.AckedMode == AC_AUDIO_MODE_REJECTED)
		{
			if (Now >= NextRequestSeconds)
			{
				IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now, TEXT("rejected"));
			}
			break;
		}
		// The arm token: the bridge published generation + SUPPRESSED + suppress_cutover_seq ATOMICALLY
		// at arm, so a coherent snapshot pairs the exact expected next generation with a consistent
		// cutover. Require the EXACT BumpAudioModeGeneration(G0) (not >= G0) + matching epoch + SUPPRESSED; the
		// cutover is valid even when 0 (ring seq starts at 0 = nothing voiced before suppression).
		if (Control.Generation == RequestExpectedControlGen
			&& Control.Epoch == RequestEpoch
			&& (Control.Flags & AC_AUDIO_SUPPRESSED) != 0u)
		{
			LatchBaseline(Control);
			Ownership = EOwnership::Active;
			// Do NOT flush the retained window here (rv-708-2 #2): if this arm tick is out-of-world the
			// flush would count-drop the whole retained set at the finish line. The Active consume path
			// flushes it on the first in-world tick instead (the retained set is bounded + recent).
			UE_LOG(LogAcAudio, Log,
				TEXT("[audio] REPLAY ARMED: baseline seq=%u gen=%u epoch=%u retained=%d (rendering; certified handoff pending RING_DRAINED)"),
				RenderBaselineSeq, RenderGeneration, RenderEpoch, RetainBuffer.Num());
			break;
		}
		// Still waiting. A safety re-request (long throttle) recovers a lost request without churning.
		if (Now >= NextRequestSeconds)
		{
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now, TEXT("pending_retry"));
		}
		break;
	}

	case EOwnership::Active:
	{
		if (bDirectEmissionDesired)
		{
			IssueModeRequest(Control, AC_AUDIO_MODE_EMITTING, Now, TEXT("original_view"));
			break;
		}
		// Rendering continues from the held baseline. The certified handoff may still be outstanding
		// (waiting on RING_DRAINED) or blocked by a stall. Drive recovery ONLY on a fault/reject, with
		// a fresh generation; a re-drain under the SAME epoch keeps the baseline (LatchBaseline runs
		// only in the Pending->Active transition, so the re-armed cutover is correctly ignored).
		const bool bFault = (Control.Flags & AC_AUDIO_FAULT) != 0u;
		const bool bRejected = Control.AckedModeGen == OwnedModeGen && Control.AckedMode == AC_AUDIO_MODE_REJECTED;
		if ((bFault || bRejected) && Now >= NextRequestSeconds)
		{
			UE_LOG(LogAcAudio, Log, TEXT("[audio] REPLAY %s under gen=%u -- re-requesting a fresh generation (baseline kept seq=%u)"),
				bFault ? TEXT("FAULT") : TEXT("rejected"), Control.Generation, RenderBaselineSeq);
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now,
				bFault ? TEXT("fault_recovery") : TEXT("active_rejected"));
		}
		break;
	}

	case EOwnership::DirectPending:
	{
		if (!bDirectEmissionDesired)
		{
			// Exit may arrive after the fresh frame issued EMITTING but before its drain ACK.
			// Publish a newer fail-closed REPLAY transaction immediately. The bridge replaces
			// a pending EMITTING identity with this newer REPLAY while suppression stays armed.
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now,
				TEXT("cancel_pending_original_view"));
			break;
		}
		if (Control.Epoch != RequestEpoch)
		{
			ResetOwnershipKeepLatch(TEXT("direct_pending_epoch_change"));
			break;
		}
		if ((Control.Flags & AC_AUDIO_FAULT) != 0u)
		{
			bDirectEmissionDesired = false;
			if (Now >= NextRequestSeconds)
			{
				IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now,
					TEXT("emitting_fault_recovery"));
			}
			break;
		}
		if (Control.AckedModeGen == OwnedModeGen &&
			Control.AckedMode == AC_AUDIO_MODE_REJECTED)
		{
			UE_LOG(LogAcAudio, Warning,
				TEXT("[audio] EMITTING rejected: mode_gen=%u; remaining on REPLAY"),
				OwnedModeGen);
			bDirectEmissionDesired = false;
			Ownership = EOwnership::Active;
			break;
		}
		const bool bDirectCertified =
			Control.Generation == RequestExpectedControlGen
			&& Control.Epoch == RequestEpoch
			&& (Control.Flags & AC_AUDIO_READY_EMITTING) == AC_AUDIO_READY_EMITTING
			&& (Control.Flags & (AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED |
				AC_AUDIO_FAULT)) == 0u
			&& (Control.Flags & AC_AUDIO_EGRESS_CLEAN) != 0u
			&& Control.AckedMode == AC_AUDIO_MODE_EMITTING
			&& Control.AckedModeGen == OwnedModeGen;
		if (bDirectCertified)
		{
			Ownership = EOwnership::Direct;
			bHaveBaseline = false;
			RenderBaselineSeq = 0u;
			RenderEpoch = 0u;
			RenderGeneration = 0u;
			DiscardRetained(TEXT("direct_emission"));
			DeferredInterfaceCues.Reset();
			bDirectVoicesCleaned = false;
			UE_LOG(LogAcAudio, Log,
				TEXT("[audio] EMITTING certified: mode_gen=%u gen=%u epoch=%u; UE replay disabled"),
				OwnedModeGen, Control.Generation, Control.Epoch);
		}
		break;
	}

	case EOwnership::Direct:
		if (!bDirectEmissionDesired)
		{
			IssueModeRequest(Control, AC_AUDIO_MODE_REPLAY, Now, TEXT("remastered_return"));
		}
		break;
	}
}

bool UAcAudioDomain::IssueModeRequest(const FAcAudioControlState& Control, uint32 DesiredMode,
	double Now, const TCHAR* Why)
{
	FAcBridgeInputWriter* Writer = Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (Writer == nullptr)
	{
		return false; // input not up yet; stay in the current state and retry next tick
	}
	// STAGE the candidate identity and publish it FIRST; commit our expected (RequestBaseGen, epoch,
	// mode_gen) ONLY after the write succeeds (rv-708-1 #1). Mutating them before a failed publish would
	// leave UE expecting a generation/mode_gen the bridge never received -- it could then arm the OLD
	// in-flight request while UE waits on the new identity, stranding the handshake. The domain owns
	// AcAudioRequest (sole writer); the candidate mode_gen is strictly above both our last and the
	// bridge's last acked, skipping 0, so a reused section's stale request/ack can never alias ours.
	uint32 CandidateModeGen = 0u;
	if (!FAcAudioModeGenerationPolicy::TryAllocate(
		OwnedModeGen, Control.AckedModeGen, CandidateModeGen))
	{
		UE_LOG(LogAcAudio, Error,
			TEXT("[audio] cannot allocate mode_gen: request=%u ack=%u"),
			OwnedModeGen, Control.AckedModeGen);
		return false;
	}
	if (!Writer->WriteAudioRequest(CandidateModeGen, DesiredMode))
	{
		return false; // input mutex busy / protocol mismatch; identity unchanged, retry next tick
	}
	// Published -- commit the identity we just wrote (re-snapshot G0 + epoch on EVERY request; a retry
	// must not reuse a stale G0). The arm token is the EXACT BumpAudioModeGeneration(RequestBaseGen).
	OwnedModeGen = CandidateModeGen;
	RequestBaseGen = Control.Generation;
	RequestEpoch = Control.Epoch;
	RequestExpectedControlGen = BumpAudioModeGeneration(Control.Generation);
	RequestedMode = DesiredMode;
	if (DesiredMode == AC_AUDIO_MODE_EMITTING)
	{
		Ownership = EOwnership::DirectPending;
	}
	else if (Ownership == EOwnership::Idle || Ownership == EOwnership::Off ||
		Ownership == EOwnership::Direct || Ownership == EOwnership::DirectPending)
	{
		Ownership = EOwnership::Pending;
		RetainBuffer.Reset();
		bDirectVoicesCleaned = false;
	}
	NextRequestSeconds = Now + 2.0; // safety/reject/fault re-request throttle
	UE_LOG(LogAcAudio, Log,
		TEXT("[audio] %s requested (%s): mode_gen=%u G0=%u expected_gen=%u epoch=%u"),
		DesiredMode == AC_AUDIO_MODE_EMITTING ? TEXT("EMITTING") : TEXT("REPLAY"),
		Why, OwnedModeGen, RequestBaseGen, RequestExpectedControlGen, RequestEpoch);
	return true;
}

void UAcAudioDomain::LatchBaseline(const FAcAudioControlState& Control)
{
	// Captured ONCE, on the OFF->ON transition (the arm token). Kept across an active-REPLAY re-drain.
	RenderBaselineSeq = Control.SuppressCutoverSeq;
	RenderEpoch = Control.Epoch;
	RenderGeneration = Control.Generation;
	bHaveBaseline = true;
}

void UAcAudioDomain::FlushRetained(const FAcFrameContextV2& Ctx)
{
	for (const FAcSoundVoice& Voice : RetainBuffer)
	{
		if (Voice.Ordinal >= RenderBaselineSeq)
		{
			RenderVoice(Voice, Ctx); // UE-owned (voiced silently by the client after arm)
		}
		else
		{
			++PreCutoverDiscarded; // client already made this audible before suppression
		}
	}
	RetainBuffer.Reset();
}
