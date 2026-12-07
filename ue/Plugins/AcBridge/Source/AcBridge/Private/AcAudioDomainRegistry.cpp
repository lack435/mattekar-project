// AcAudioDomainRegistry.cpp -- the DID -> USoundWave resolver (PR-B) for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change). Covers the committed sound registry load
// (LoadRegistry / GetRegistryEntryCount), the complete-registry prewarm (PrewarmRegistryWaves /
// CountResidentRegistryWaves) and its cookless deferred retry (TickCooklessRegistryPrewarm), the
// per-voice resolver (ResolveSound) + async completion (OnSoundLoaded), and the ac.audio.ResolveTest
// verification hook (TickResolveTestHook).

#include "AcAudioDomain.h"

#include "AcSoundRegistry.h"
#include "MattekarRenditionSubsystem.h" // IsTransitionActive / GetStatusSnapshotRef (rendition family choice)
#include "MattekarRenditionCatalog.h"
#include "AcBridgeLog.h"

#include "Sound/SoundWave.h"
#include "Engine/StreamableManager.h" // FStreamableManager::RequestAsyncLoad
#include "HAL/IConsoleManager.h"      // TAutoConsoleVariable
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"   // LoadObject

// Committed, generated DID->USoundWave registry (the AcBridgeCommandlets audio-bus generator
// authors it under /Game/Mattekar/Audio). Absent on a fresh checkout until the generator runs.
static const TCHAR* const kAcAudioSoundRegistryPath = TEXT("/Game/Mattekar/Audio/DA_AcSoundRegistry.DA_AcSoundRegistry");

// PR-B verification hook: set to a Wave DID (decimal, e.g. 167773100 for 0x0A0003AC) to have
// the audio domain test-resolve it next tick, log the outcome + resolver counters, and clear.
static TAutoConsoleVariable<int32> CVarAudioResolveTest(
	TEXT("ac.audio.ResolveTest"), 0,
	TEXT("Set to a Wave DID (decimal) to async-resolve it through the sound registry once; the "
	     "audio domain logs the result and resets this to 0."),
	ECVF_Default);

static bool IsAudioInterfaceCueDid(uint32 Did)
{
	for (uint8 Value = 0; Value < static_cast<uint8>(EAcInterfaceSoundCue::Count); ++Value)
	{
		if (UAcAudioDomain::GetInterfaceSoundDid(static_cast<EAcInterfaceSoundCue>(Value)) == Did)
		{
			return true;
		}
	}
	return false;
}

void UAcAudioDomain::LoadRegistry()
{
	if (SoundRegistry != nullptr)
	{
		return;
	}
	// One-time load at Initialize (never on the tick). Missing on a fresh checkout until the
	// generator has run + the asset is committed -- the resolver then treats every DID as missing.
	SoundRegistry = LoadObject<UAcSoundRegistry>(nullptr, kAcAudioSoundRegistryPath);
	if (SoundRegistry == nullptr)
	{
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] sound registry not found at %s -- DID resolution disabled (run the audio-bus generator)"),
			kAcAudioSoundRegistryPath);
	}
	else
	{
		UE_LOG(LogAcAudio, Log, TEXT("[audio] sound registry loaded: %d wave(s)"), SoundRegistry->Waves.Num());
	}
}

int32 UAcAudioDomain::GetRegistryEntryCount() const
{
	return SoundRegistry != nullptr ? SoundRegistry->Waves.Num() : 0;
}

void UAcAudioDomain::PrewarmRegistryWaves()
{
	bRegistryPrewarmRequested = SoundRegistry != nullptr;
	bRegistryPrewarmFailed = SoundRegistry == nullptr;
	if (SoundRegistry == nullptr)
	{
		return;
	}
	// Client suppression makes a first-use async miss audible as a missing one-shot. Prewarm the complete
	// imported corpus before readiness instead of guessing which World sounds a session will encounter.
	// The registry is the frozen 786-wave denominator, so this loop is bounded and version-controlled.
	// A deliberate cost (#4906): the corpus is 16-bit PCM, about 58 MB held for the session, spread evenly (its
	// largest 100 waves are 29 MB, one 106 s track 4.9 MB). Loading a wave at first use instead either reads and
	// hashes it on the game thread when its sound fires (up to 4.9 MB) or drops that first play.
	for (const TPair<int32, TSoftObjectPtr<USoundWave>>& Entry : SoundRegistry->Waves)
	{
		ResolveSound(static_cast<uint32>(Entry.Key));
		if (MissingDids.Contains(Entry.Key) && !bRegistryPrewarmFailed)
		{
			bRegistryPrewarmFailed = true;
			UE_LOG(LogAcAudio, Error,
				TEXT("[audio] complete registry prewarm failed: Wave DID 0x%08X could not be resolved"),
				static_cast<uint32>(Entry.Key));
		}
	}
	UE_LOG(LogAcAudio, Log,
		TEXT("[audio] registry prewarm requested: total=%d resident=%d (runtime=%d) pending=%d missing=%d"),
		SoundRegistry->Waves.Num(), CountResidentRegistryWaves(), RuntimeResidentWaves.Num(),
		PendingLoads.Num(), MissingDids.Num());
}

USoundWave* UAcAudioDomain::ResolveSound(uint32 Did, bool bRetailOnly)
{
	if (bRetailOnly)
	{
		// The Original View route is sourced from the player's retail PCM archive.
		USoundWave* Wave = EnsureRuntimeWaveResident(Did);
		if (Wave)
		{
			++SoundsResolved;
		}
		else
		{
			++SoundsPending;
		}
		return Wave;
	}
	const int32 Key = static_cast<int32>(Did); // DIDs are 0x0A......, well within positive int32
	if (RenditionSubsystem != nullptr && RenditionSubsystem->IsTransitionActive())
	{
		// A runtime wave is rendition-independent, so it stays audible across a rendition cut.
		if (const TObjectPtr<USoundWave>* RuntimeDuringCut = RuntimeResidentWaves.Find(Key))
		{
			if (RuntimeDuringCut->Get() != nullptr) { ++SoundsResolved; return RuntimeDuringCut->Get(); }
		}
		if (const TObjectPtr<USoundWave>* ResidentDuringCut = PrewarmedWaves.Find(Key))
		{
			++SoundsResolved;
			return ResidentDuringCut->Get();
		}
		++SoundsPending;
		return nullptr;
	}
	EMattekarRenditionChoiceV1 Requested = EMattekarRenditionChoiceV1::Classic;
	if (RenditionSubsystem != nullptr)
	{
		for (const FMattekarRenditionFamilyStatus& Family :
			RenditionSubsystem->GetStatusSnapshotRef().Families)
		{
			if (Family.Family == EMattekarRenditionFamily::AudioSources)
			{
				Requested = Family.Effective;
				break;
			}
		}
	}
	// ADR 0033 P3 runtime-sound route: when the rendition route selects RuntimeArchive for this DID,
	// build a UAcRuntimeSoundWave from the configured ACWV archive instead of loading a cooked wave.
	// The runtime wave is the retail SOURCE PCM (Classic audio), so it is planned under Classic
	// regardless of the session's visual rendition -- mirroring the skeletal slice's hardcoded
	// Classic. Runtime waves live in RuntimeResidentWaves (NOT PrewarmedWaves, which the rendition
	// transaction swaps), so a built wave persists across transitions and its budget is charged once.
	if (USoundWave* Runtime = EnsureRuntimeWaveResident(Did))
	{
		++SoundsResolved;
		return Runtime;
	}
	if (Requested == EMattekarRenditionChoiceV1::Classic)
	{
		// Classic audio has one source on every runtime surface. A missing/broken Local archive is a
		// runtime-only failure, not a reason to chase an imported SoundWave package.
		++SoundsPending;
		return nullptr;
	}
	FSoftObjectPath Path;
	FString CandidateIdentity;
	uint64 CatalogEpoch = 0;
	bool bCatalogCandidate = false;
	if (!BuildWavePlan(Did, Requested, Path, CandidateIdentity, CatalogEpoch, bCatalogCandidate))
	{
		MissingDids.Add(Key);
		++SoundsMissing;
		return nullptr;
	}
	if (const TObjectPtr<USoundWave>* Resident = PrewarmedWaves.Find(Key))
	{
		if (WaveCandidateIdentities.FindRef(Key) == CandidateIdentity &&
			WaveCatalogEpochs.FindRef(Key) == CatalogEpoch)
		{
			++SoundsResolved;
			return Resident->Get();
		}
		PrewarmedWaves.Remove(Key);
		WaveCandidateIdentities.Remove(Key);
		WaveCatalogEpochs.Remove(Key);
	}
	if (MissingDids.Contains(Key))
	{
		++SoundsMissing;
		return nullptr;
	}
	if (USoundWave* Wave = Cast<USoundWave>(Path.ResolveObject()))
	{
		PrewarmedWaves.Add(Key, Wave);
		WaveCandidateIdentities.Add(Key, CandidateIdentity);
		WaveCatalogEpochs.Add(Key, CatalogEpoch);
		++SoundsResolved;
		return Wave;
	}
	// Not resident. A registry entry with no usable target (empty/malformed soft ref) can never load,
	// so latch it missing now -- otherwise it never kicks a load, OnSoundLoaded never fires, and it
	// would report "pending" on every call forever (rv-19824-19).
	if (!Path.IsValid())
	{
		MissingDids.Add(Key);
		++SoundsMissing;
		return nullptr;
	}
	// Kick a single async load (never synchronous -- that would block the tick) and drop this voice
	// for now; it is resident on a later frame.
	if (!PendingLoads.Contains(Key))
	{
		PendingLoads.Add(Key);
		FPendingWaveLoad& Pending = PendingWavePlans.Add(Key);
		Pending.Path = Path;
		Pending.CandidateIdentity = MoveTemp(CandidateIdentity);
		Pending.CatalogEpoch = CatalogEpoch;
		Pending.bCatalogCandidate = bCatalogCandidate;
		const TSharedPtr<FStreamableHandle> Handle = Streamable.RequestAsyncLoad(Path,
			FStreamableDelegate::CreateUObject(this, &UAcAudioDomain::OnSoundLoaded, Key));
		if (!Handle.IsValid())
		{
			// A rejected request has no completion callback. Resolve it through the normal failure path
			// immediately so a required prewarm cannot leave ownership waiting forever.
			OnSoundLoaded(Key);
		}
	}
	++SoundsPending;
	return nullptr;
}

void UAcAudioDomain::OnSoundLoaded(int32 Did)
{
	PendingLoads.Remove(Did);
	FPendingWaveLoad Pending;
	if (!PendingWavePlans.RemoveAndCopyValue(Did, Pending)) { return; }
	USoundWave* const Wave = Cast<USoundWave>(Pending.Path.ResolveObject());
	if (Wave == nullptr)
	{
		if (Pending.bCatalogCandidate && !Pending.CandidateIdentity.IsEmpty())
		{
			FailedWaveCandidates.FindOrAdd(Did).Add(Pending.CandidateIdentity);
			// Candidate failure falls atomically to the explicit legacy registry plan.
			ResolveSound(static_cast<uint32>(Did));
			return;
		}
		MissingDids.Add(Did);
		if (bRegistryPrewarmRequested && !bRegistryPrewarmFailed)
		{
			bRegistryPrewarmFailed = true;
			UE_LOG(LogAcAudio, Error,
				TEXT("[audio] complete registry prewarm failed: Wave DID 0x%08X failed to load"),
				static_cast<uint32>(Did));
		}
		if (AmbientScheduler.GetSoundDids().Contains(static_cast<uint32>(Did)))
		{
			bAmbientPrewarmFailed = true;
			UE_LOG(LogAcAudio, Error,
				TEXT("[audio] P4 ambience disabled: frozen Wave DID 0x%08X failed to load"),
				static_cast<uint32>(Did));
		}
		if (IsAudioInterfaceCueDid(static_cast<uint32>(Did)))
		{
			bInterfacePrewarmFailed = true;
			UE_LOG(LogAcAudio, Error,
				TEXT("[audio] P4 interface disabled: frozen Wave DID 0x%08X failed to load"),
				static_cast<uint32>(Did));
		}
	}
	else
	{
		// TSoftObjectPtr does not keep its target resident after the async handle completes. Hold a
		// reflected strong reference so a later GC cannot silently undo the complete-registry prewarm.
		PrewarmedWaves.Add(Did, Wave);
		WaveCandidateIdentities.Add(Did, Pending.CandidateIdentity);
		WaveCatalogEpochs.Add(Did, Pending.CatalogEpoch);
	}
}

int32 UAcAudioDomain::CountResidentRegistryWaves() const
{
	// A registry DID is resident either as a cooked wave (PrewarmedWaves) or a runtime wave
	// (RuntimeResidentWaves). Count DISTINCT registry DIDs across both -- the two maps can overlap
	// (a rendition transaction may load a cooked wave for a runtime DID into PrewarmedWaves), so a
	// size sum would over-count. Registry-scoped so stray non-registry entries never inflate the count.
	if (SoundRegistry == nullptr) { return 0; }
	int32 Resident = 0;
	for (const TPair<int32, TSoftObjectPtr<USoundWave>>& Entry : SoundRegistry->Waves)
	{
		if (PrewarmedWaves.Contains(Entry.Key) || RuntimeResidentWaves.Contains(Entry.Key))
		{
			++Resident;
		}
	}
	return Resident;
}

void UAcAudioDomain::TickResolveTestHook()
{
	if (const int32 TestDid = CVarAudioResolveTest.GetValueOnGameThread(); TestDid != LastResolveTestDid)
	{
		LastResolveTestDid = TestDid;
		if (TestDid != 0)
		{
			USoundWave* Wave = ResolveSound(static_cast<uint32>(TestDid));
			UE_LOG(LogAcAudio, Log,
				TEXT("[audio] ResolveTest DID=0x%08X -> %s | registry=%s(%d) resolved=%llu pending=%llu missing=%llu"),
				static_cast<uint32>(TestDid), Wave ? *Wave->GetName() : TEXT("<not resident>"),
				HasRegistry() ? TEXT("yes") : TEXT("no"), GetRegistryEntryCount(),
				SoundsResolved, SoundsPending, SoundsMissing);
		}
	}
}

void UAcAudioDomain::TickCooklessRegistryPrewarm(double Now)
{
	// Cookless deferred registry prewarm. The runtime sound route cannot be PLANNED until the rendition
	// subsystem publishes its renderer capability + catalog, which happens AFTER this domain's
	// Initialize -- so the boot PrewarmRegistryWaves cannot make the 786 registry waves resident, and
	// (since a cookless build has no cooked SoundWave uassets to fall back to) audio ownership would
	// never engage. Retry once the route is ready and no rendition transition is in flight (ResolveSound
	// only builds runtime waves outside a transition). A cheap one-wave probe gates the full 786-wave
	// pass so we do not re-walk the registry every tick while the route is still coming up. Cookless-only
	// (a zero-container Local set): a cooked or hybrid build resolves its waves through the cooked path
	// and never enters here. Independent of the rendition transition COMMITTING -- the runtime sound
	// route needs only the published catalog/capability, not a committed generation (so a blocked
	// cross-family commit does not gate audio). The deadline is armed as soon as we know the build is
	// cookless and the registry is short, INDEPENDENT of subsystem readiness, so a missing rendition
	// subsystem (no participant registered) still fails closed loudly instead of hanging idle forever.
	if (bOwnershipLatched && bRuntimeSoundCookless &&
		bRegistryPrewarmRequested && !bRegistryPrewarmFailed && SoundRegistry != nullptr &&
		CountResidentRegistryWaves() != SoundRegistry->Waves.Num())
	{
		if (RuntimeRegistryPrewarmDeadlineSeconds == 0.0)
		{
			RuntimeRegistryPrewarmDeadlineSeconds = Now + 30.0;
		}
		// Only attempt the build once the archive is bound AND the route is plannable. A cookless set
		// whose archive never bound (bRuntimeSoundReady stays false) can never fill the registry, so the
		// probe is skipped and the deadline branch fails closed loudly rather than hanging idle.
		const bool bCanAttempt = bRuntimeSoundReady &&
			RenditionSubsystem != nullptr && !RenditionSubsystem->IsTransitionActive();
		uint32 ProbeDid = 0;
		if (bCanAttempt)
		{
			for (const TPair<int32, TSoftObjectPtr<USoundWave>>& Entry : SoundRegistry->Waves)
			{
				if (Entry.Key > 0) { ProbeDid = static_cast<uint32>(Entry.Key); break; }
			}
		}
		if (bCanAttempt && ProbeDid != 0 && EnsureRuntimeWaveResident(ProbeDid) != nullptr)
		{
			// Route is ready: this pass resolves every registry wave through the runtime archive.
			PrewarmRegistryWaves();
			if (CountResidentRegistryWaves() != SoundRegistry->Waves.Num())
			{
				// The route is ready (the probe built a wave) yet the registry still is not fully
				// resident -- a genuine archive/registry mismatch, not a boot-timing gap. Fail closed
				// (loud) rather than re-walking the registry every tick forever.
				bRegistryPrewarmFailed = true;
				UE_LOG(LogAcAudio, Error,
					TEXT("[audio] cookless registry prewarm incomplete: runtime route ready but %d/%d "
					     "registry waves resident (archive/registry mismatch)"),
					CountResidentRegistryWaves(), SoundRegistry->Waves.Num());
			}
		}
		else if (Now >= RuntimeRegistryPrewarmDeadlineSeconds)
		{
			// The route never became ready in the budget -- e.g. the sound archive never bound
			// (missing/unreadable in this cookless install), no rendition subsystem/participant, or the
			// renderer capability/catalog never published. Fail closed loudly so a broken cookless
			// install is a diagnostic, not a silent idle audio owner.
			bRegistryPrewarmFailed = true;
			UE_LOG(LogAcAudio, Error,
				TEXT("[audio] cookless registry prewarm timed out: the runtime sound route never became "
				     "ready (archive_ready=%d subsystem=%d transition=%d); audio ownership cannot engage"),
				bRuntimeSoundReady ? 1 : 0,
				RenditionSubsystem != nullptr ? 1 : 0,
				(RenditionSubsystem != nullptr && RenditionSubsystem->IsTransitionActive()) ? 1 : 0);
		}
	}
}
