// AcAudioDomainRendition.cpp -- rendition-aware wave sourcing for UAcAudioDomain, split out of
// AcAudioDomain.cpp to shrink that translation unit. These are the SAME UAcAudioDomain members,
// defined out-of-line in their own TU (no behavior change, no header change). Covers the ADR 0025
// rendition participant (FAcAudioRenditionParticipant + RegisterRenditionParticipant /
// UnregisterRenditionParticipant / GetRenditionResidentKeys / CaptureRenditionContinuity /
// BuildWavePlan) and the ADR 0033 P3 runtime-sound archive route (ConfigureRuntimeSoundArchive /
// RecordFailedRuntimeWaveRoute / ResolveRuntimeWaveArchive / EnsureRuntimeWaveResident / the
// WITH_DEV_AUTOMATION_TESTS ResolveRuntimeSoundForProof driver).

#include "AcAudioDomain.h"

#include "AcSoundRegistry.h"
#include "AcAudioLoudness.h"
#include "AcRuntimeContentArchive.h" // ADR 0033 P3: FAcRuntimeContentArchive (sound record reader)
#include "AcRuntimeSound.h"          // ADR 0033 P3: FAcRuntimeSound::Decode + UAcRuntimeSoundWave
#include "MattekarRenditionSubsystem.h"
#include "MattekarRenditionCatalog.h"
#include "MattekarContentBootstrap.h" // FMattekarContentBootstrap::GetSnapshot + Local set snapshot types
#include "AcBridgeLog.h"
#include "Util/AcManifest.h"
#include "Misc/CommandLine.h" // FCommandLine::Get (runtime budget / archive override parse)
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"       // FParse::Value
#include "Misc/Paths.h"

#include "Sound/SoundWave.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "UObject/SoftObjectPath.h"  // FSoftObjectPath (wave plan paths)
#include "UObject/StrongObjectPtr.h" // TStrongObjectPtr (staged rendition wave strong refs)

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	// Decode a 64-char lowercase-or-upper hex digest to 32 bytes; empty on any malformed input.
	// Milestone C binds the runtime sound route's exact-artifact identity to the accepted Local set's
	// hex content id and recorded artifact hash (mirrors skeletal's DecodeSkeletalHexDigest).
	bool DecodeSoundHexDigest(const FString& Text, TArray<uint8>& Out)
	{
		Out.Reset();
		if (Text.Len() != 64)
		{
			return false;
		}
		Out.Reserve(32);
		auto Nibble = [](TCHAR Character) -> int32
		{
			if (Character >= '0' && Character <= '9') { return Character - '0'; }
			if (Character >= 'a' && Character <= 'f') { return Character - 'a' + 10; }
			if (Character >= 'A' && Character <= 'F') { return Character - 'A' + 10; }
			return -1;
		};
		for (int32 Index = 0; Index < 64; Index += 2)
		{
			const int32 High = Nibble(Text[Index]);
			const int32 Low = Nibble(Text[Index + 1]);
			if (High < 0 || Low < 0)
			{
				Out.Reset();
				return false;
			}
			Out.Add(static_cast<uint8>((High << 4) | Low));
		}
		return true;
	}
}

namespace
{
	struct FAcAudioRenditionLoadOperation
	{
		FMattekarRenditionPrepareContext Context;
		TArray<int32> Dids;
		TArray<FSoftObjectPath> Paths;
		TArray<FString> CandidateIdentities;
		TArray<uint64> CatalogEpochs;
		TArray<bool> CatalogCandidates;
		TSharedPtr<FStreamableHandle> LoadHandle;
	};

	struct FAcPreparedRenditionWaves
	{
		TMap<int32, TObjectPtr<USoundWave>> Waves;
		TMap<int32, FString> CandidateIdentities;
		TMap<int32, uint64> CatalogEpochs;
		TArray<TStrongObjectPtr<USoundWave>> StrongWaves;
		TArray<uint8> Continuity;
		TSharedPtr<FStreamableHandle> LoadHandle;
	};

	bool AudioContinuityCompatible(
		TArrayView<const uint8> Prepared, TArrayView<const uint8> Current)
	{
		// ADR 0025 keeps voice, source-event, and mode ownership independent of
		// rendition preparation. A prepared source-wave cache contains immutable
		// assets and remains valid across every live audio cursor discontinuity;
		// Abort still cancels its async request and Commit rebases the full token.
		return Prepared.Num() == Current.Num() && Prepared.Num() >= 16;
	}
}

class FAcAudioRenditionParticipant final
	: public IMattekarRenditionParticipant,
	  public TSharedFromThis<FAcAudioRenditionParticipant>
{
public:
	explicit FAcAudioRenditionParticipant(UAcAudioDomain& InOwner) : Owner(&InOwner) {}
	virtual FName GetParticipantId() const override { return TEXT("audio.source_waves"); }
	virtual uint8 GetFamilyMask() const override
	{
		return 1u << static_cast<uint8>(EMattekarRenditionFamily::AudioSources);
	}
	virtual EMattekarRenditionServiceCapability GetServiceCapabilities() const override
	{
		// ADR 0033 P3: advertise the runtime-cache capability only once the sound archive is ready,
		// exactly like the skeletal participant. Captured once at registration, so ConfigureRuntime-
		// SoundArchive runs before RegisterRenditionParticipant.
		const UAcAudioDomain* Domain = Owner.Get();
		return Domain != nullptr && Domain->bRuntimeSoundReady
			? EMattekarRenditionServiceCapability::RuntimeContentCacheV1
			: EMattekarRenditionServiceCapability::None;
	}
	virtual void GetResidentKeys(TArray<uint64>& OutKeys) const override
	{
		if (const UAcAudioDomain* Domain = Owner.Get()) { Domain->GetRenditionResidentKeys(OutKeys); }
		else { OutKeys.Reset(); }
	}
	virtual bool CaptureContinuity(TArray<uint8>& OutBytes) const override
	{
		return Owner.IsValid() && Owner->CaptureRenditionContinuity(OutBytes);
	}
	virtual void Prepare(
		const FMattekarRenditionPrepareContext& Context,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed) override
	{
		UAcAudioDomain* Domain = Owner.Get();
		if (Domain == nullptr || Domain->RenditionSubsystem == nullptr ||
			Context.ResidentKeys.Num() > FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant ||
			static_cast<uint64>(Context.ResidentKeys.Num()) >
				FMattekarRenditionLimits::ParticipantPendingLoads)
		{
			Failed(TEXT("AudioPrepareBoundedFailure"));
			return;
		}
		TSharedRef<FAcAudioRenditionLoadOperation> Operation =
			MakeShared<FAcAudioRenditionLoadOperation>();
		Operation->Context = Context;
		const EMattekarRenditionChoiceV1 Requested =
			Context.ProposedEffective.Get(EMattekarRenditionFamily::AudioSources);
		for (uint64 ResidentKey : Context.ResidentKeys)
		{
			if (ResidentKey == 0 || ResidentKey > MAX_uint32) { Failed(TEXT("AudioResidentKeyInvalid")); return; }
			// ADR 0033 zero-cook: a DID served by the runtime sound archive is made resident here as a
			// rendition-independent UAcRuntimeSoundWave (retail Classic source PCM), mirroring the live
			// ResolveSound path, instead of being planned as a cooked SoundWave path. Runtime waves live
			// in RuntimeResidentWaves, persist across the transition, and are charged to the byte budget
			// once, so they are deliberately NOT added to the staged cooked set this transaction commits
			// into PrewarmedWaves. In a cookless build no cooked AC Portal SoundWave uasset exists, so
			// planning one would fail the whole atomic cross-family transition on an audio gap the
			// runtime archive already covers.
			if (Domain->EnsureRuntimeWaveResident(static_cast<uint32>(ResidentKey)) != nullptr)
			{
				continue;
			}
			FSoftObjectPath Path;
			FString CandidateIdentity;
			uint64 CatalogEpoch = 0;
			bool bCatalogCandidate = false;
			if (!Domain->BuildWavePlan(static_cast<uint32>(ResidentKey), Requested,
					Path, CandidateIdentity, CatalogEpoch, bCatalogCandidate))
			{
				// A missing Classic archive entry is the audio owner's terminal missing-asset
				// presentation; it must not abort an otherwise valid cross-family transition.
				if (Requested == EMattekarRenditionChoiceV1::Classic)
				{
					continue;
				}
				Failed(TEXT("AudioWaveCandidateUnavailable"));
				return;
			}
			if (!bCatalogCandidate && Requested != EMattekarRenditionChoiceV1::Classic)
			{
				Failed(TEXT("AudioWaveCandidateUnavailable"));
				return;
			}
			Operation->Dids.Add(static_cast<int32>(ResidentKey));
			Operation->Paths.Add(Path);
			Operation->CandidateIdentities.Add(MoveTemp(CandidateIdentity));
			Operation->CatalogEpochs.Add(CatalogEpoch);
			Operation->CatalogCandidates.Add(bCatalogCandidate);
		}
		const uint64 OperationKey = (Context.TransactionToken << 8) |
			static_cast<uint8>(Context.AttemptIndex);
		LatestOperationKey = OperationKey;
		Operations.Reset();
		Prepared.Reset();
		Operations.Add(OperationKey, Operation);
		if (Operation->Paths.IsEmpty())
		{
			Operations.Remove(OperationKey);
			FAcPreparedRenditionWaves Empty;
			Empty.Continuity = Context.ContinuitySnapshot;
			Prepared.Add(Context.TransactionToken, MoveTemp(Empty));
			TSharedRef<FMattekarRenditionPreparedHandle> Handle =
				MakeShared<FMattekarRenditionPreparedHandle>();
			Handle->PayloadIdentity = Context.TransactionToken;
			Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle);
			Ready(Handle);
			return;
		}
		TWeakPtr<FAcAudioRenditionParticipant> WeakThis = AsShared();
		// The prepare runs against the transaction deadline: load ahead of bulk world
		// streaming, which can queue hundreds of packages at startup (#3971).
		Operation->LoadHandle = Domain->Streamable.RequestAsyncLoad(
			Operation->Paths,
			FStreamableDelegate::CreateLambda(
				[WeakThis, OperationKey, Token = Context.TransactionToken,
				 Ready, Failed]() mutable
				{
					if (TSharedPtr<FAcAudioRenditionParticipant> Participant = WeakThis.Pin())
					{
						Participant->CompletePrepare(
							OperationKey, Token, MoveTemp(Ready), MoveTemp(Failed));
					}
				}),
			FStreamableManager::AsyncLoadHighPriority);
		if (!Operation->LoadHandle.IsValid())
		{
			Operations.Remove(OperationKey);
			Failed(TEXT("AudioAsyncLoadNotStarted"));
		}
	}
	virtual bool RebaseContinuity(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle&) override
	{
		FAcPreparedRenditionWaves* Staged = Prepared.Find(Context.TransactionToken);
		TArray<uint8> Current;
		if (Staged == nullptr || !Owner.IsValid() ||
			!Owner->CaptureRenditionContinuity(Current) ||
			!AudioContinuityCompatible(Context.ContinuitySnapshot, Current))
		{
			return false;
		}
		Staged->Continuity = MoveTemp(Current);
		return true;
	}
	virtual void Commit(
		const FMattekarRenditionPrepareContext& Context,
		const FMattekarRenditionPreparedHandle&) override
	{
		UAcAudioDomain* Domain = Owner.Get();
		FAcPreparedRenditionWaves Staged;
		if (Domain == nullptr || !Prepared.RemoveAndCopyValue(Context.TransactionToken, Staged)) { return; }
		Domain->PrewarmedWaves = MoveTemp(Staged.Waves);
		Domain->WaveCandidateIdentities = MoveTemp(Staged.CandidateIdentities);
		Domain->WaveCatalogEpochs = MoveTemp(Staged.CatalogEpochs);
		Domain->CommittedRenditionWaveHandle = MoveTemp(Staged.LoadHandle);
		Operations.Remove((Context.TransactionToken << 8) |
			static_cast<uint8>(Context.AttemptIndex));
		if ((LatestOperationKey >> 8) == Context.TransactionToken) { LatestOperationKey = 0; }
	}
	virtual void Abort(
		const FMattekarRenditionPrepareContext& Context,
		TSharedPtr<const FMattekarRenditionPreparedHandle>,
		TFunction<void()> Acknowledge) override
	{
		TSharedPtr<FAcAudioRenditionLoadOperation> Operation;
		if (Operations.RemoveAndCopyValue((Context.TransactionToken << 8) |
				static_cast<uint8>(Context.AttemptIndex), Operation) && Operation.IsValid() &&
			Operation->LoadHandle.IsValid())
		{
			Operation->LoadHandle->CancelHandle();
		}
		Prepared.Remove(Context.TransactionToken);
		if ((LatestOperationKey >> 8) == Context.TransactionToken) { LatestOperationKey = 0; }
		Acknowledge();
	}

private:
	void CompletePrepare(
		uint64 OperationKey,
		uint64 Token,
		TFunction<void(TSharedPtr<const FMattekarRenditionPreparedHandle>)> Ready,
		TFunction<void(FName)> Failed)
	{
		TSharedPtr<FAcAudioRenditionLoadOperation> Operation;
		if (!Operations.RemoveAndCopyValue(OperationKey, Operation) || !Operation.IsValid()) { return; }
		UAcAudioDomain* Domain = Owner.Get();
		if (Domain == nullptr || Domain->RenditionSubsystem == nullptr ||
			!Domain->RenditionSubsystem->IsTransitionActive() || OperationKey != LatestOperationKey)
		{
			return;
		}
		const FMattekarRenditionStatusSnapshot Status =
			Domain->RenditionSubsystem->GetStatusSnapshot();
		if (OperationKey != ((static_cast<uint64>(Status.TransactionToken) << 8) |
				static_cast<uint8>(Status.AttemptIndex)))
		{
			return;
		}
		FAcPreparedRenditionWaves Staged;
		Staged.LoadHandle = Operation->LoadHandle;
		if (!Domain->CaptureRenditionContinuity(Staged.Continuity) ||
			!AudioContinuityCompatible(
				Operation->Context.ContinuitySnapshot, Staged.Continuity))
		{
			Failed(TEXT("AudioContinuityChangedDuringPrepare"));
			return;
		}
		uint64 StrongBytes = 0;
		for (int32 Index = 0; Index < Operation->Paths.Num(); ++Index)
		{
			USoundWave* Wave = Cast<USoundWave>(Operation->Paths[Index].ResolveObject());
			if (Wave == nullptr)
			{
				if (Operation->CatalogCandidates.IsValidIndex(Index) &&
					Operation->CatalogCandidates[Index] &&
					!Operation->CandidateIdentities[Index].IsEmpty())
				{
					Domain->FailedWaveCandidates.FindOrAdd(Operation->Dids[Index]).Add(
						Operation->CandidateIdentities[Index]);
				}
				// Only cooked (non-runtime) DIDs reach this async cooked-load path -- a DID served by
				// the zero-cook runtime archive was made resident in Prepare (as a rendition-independent
				// UAcRuntimeSoundWave) and never added to Operation->Paths. A cooked wave that still
				// fails to resolve is a genuine content gap and fails closed, ending the atomic
				// transition at RetainedPreviousGeneration.
				Failed(TEXT("AudioWaveCandidateLoadFailed"));
				return;
			}
			const int32 Did = Operation->Dids[Index];
			Staged.Waves.Add(Did, Wave);
			Staged.CandidateIdentities.Add(Did, Operation->CandidateIdentities[Index]);
			Staged.CatalogEpochs.Add(Did, Operation->CatalogEpochs[Index]);
			Staged.StrongWaves.Emplace(Wave);
			StrongBytes += FMattekarRenditionCachePolicy::EstimateStrongReferenceBytes(Wave);
		}
		FMattekarRenditionCacheUsage Addition;
		Addition.Entries = Staged.Waves.Num();
		Addition.StrongReferenceBytes = StrongBytes;
		if (FMattekarRenditionCachePolicy::CheckAdmission({}, Addition) !=
			EMattekarRenditionCachePressure::None)
		{
			Failed(TEXT("AudioWaveCachePressure"));
			return;
		}
		Prepared.Add(Token, MoveTemp(Staged));
		TSharedRef<FMattekarRenditionPreparedHandle> Handle =
			MakeShared<FMattekarRenditionPreparedHandle>();
		Handle->PayloadIdentity = Token;
		Handle->AccountedBytes = sizeof(FMattekarRenditionPreparedHandle) +
			Operation->Paths.Num() * sizeof(USoundWave*);
		Ready(Handle);
	}

	TWeakObjectPtr<UAcAudioDomain> Owner;
	TMap<uint64, TSharedPtr<FAcAudioRenditionLoadOperation>> Operations;
	TMap<uint64, FAcPreparedRenditionWaves> Prepared;
	uint64 LatestOperationKey = 0;
};

void UAcAudioDomain::RegisterRenditionParticipant()
{
	UGameInstance* GameInstance = GetWorld() != nullptr ? GetWorld()->GetGameInstance() : nullptr;
	RenditionSubsystem = GameInstance != nullptr
		? GameInstance->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (RenditionSubsystem == nullptr) { return; }
	TSharedRef<FAcAudioRenditionParticipant> Participant =
		MakeShared<FAcAudioRenditionParticipant>(*this);
	FString Error;
	if (RenditionSubsystem->RegisterParticipant(Participant, Error))
	{
		RenditionParticipant = Participant;
	}
	else
	{
		UE_LOG(LogAcAudio, Error, TEXT("audio rendition participant registration failed: %s"), *Error);
	}
}

void UAcAudioDomain::UnregisterRenditionParticipant()
{
	if (RenditionSubsystem != nullptr && RenditionParticipant.IsValid())
	{
		FString Error;
		if (!RenditionSubsystem->UnregisterParticipant(
				RenditionParticipant->GetParticipantId(), Error))
		{
			UE_LOG(LogAcAudio, Warning,
				TEXT("audio rendition participant unregister failed: %s"), *Error);
		}
	}
	RenditionParticipant.Reset();
	RenditionSubsystem = nullptr;
}

void UAcAudioDomain::GetRenditionResidentKeys(TArray<uint64>& OutKeys) const
{
	OutKeys.Reset();
	if (SoundRegistry == nullptr) { return; }
	// ADR 0025 suppresses the hidden client only after the complete frozen 786-wave
	// registry is resident. The P1 participant bound is 4096, leaving measured headroom
	// while retaining that established atomic audio-ownership prerequisite.
	OutKeys.Reserve(SoundRegistry->Waves.Num());
	for (const TPair<int32, TSoftObjectPtr<USoundWave>>& Pair : SoundRegistry->Waves)
	{
		if (Pair.Key > 0) { OutKeys.Add(static_cast<uint64>(Pair.Key)); }
	}
	OutKeys.Sort();
}

bool UAcAudioDomain::CaptureRenditionContinuity(TArray<uint8>& OutBytes) const
{
	struct FAudioContinuityTokenV1
	{
		uint32 PresentationGeneration = 0;
		uint32 RenderEpoch = 0;
		uint32 RenderBaselineSeq = 0;
		uint32 OwnedModeGeneration = 0;
		uint64 EventsDrained = 0;
		int32 ActiveVoices = 0;
		int32 FaithfulVoices = 0;
		int32 RetainedVoices = 0;
	};
	FAudioContinuityTokenV1 Token;
	Token.PresentationGeneration = PresentationPolicy.GetCommittedGeneration();
	Token.RenderEpoch = RenderEpoch;
	Token.RenderBaselineSeq = RenderBaselineSeq;
	Token.OwnedModeGeneration = OwnedModeGen;
	Token.EventsDrained = EventsDrained;
	for (const TPair<FName, TArray<FAcActiveVoice>>& Pair : BusVoices)
	{
		Token.ActiveVoices += Pair.Value.Num();
	}
	Token.FaithfulVoices = FaithfulRing.OccupiedCount();
	Token.RetainedVoices = RetainBuffer.Num();
	OutBytes.SetNumUninitialized(sizeof(Token));
	FMemory::Memcpy(OutBytes.GetData(), &Token, sizeof(Token));
	return OutBytes.Num() <= FMattekarRenditionP1Limits::MaxContinuityBytes;
}

bool UAcAudioDomain::BuildWavePlan(
	uint32 Did,
	EMattekarRenditionChoiceV1 Requested,
	FSoftObjectPath& OutPath,
	FString& OutCandidateIdentity,
	uint64& OutCatalogEpoch,
	bool& bOutCatalogCandidate)
{
	OutPath.Reset();
	OutCandidateIdentity.Reset();
	OutCatalogEpoch = 0;
	bOutCatalogCandidate = false;
	const uint64 CurrentCatalogEpoch = RenditionSubsystem != nullptr
		? RenditionSubsystem->GetStatusSnapshotRef().CatalogEpoch : 0;
	if (FailedWaveCandidateCatalogEpoch != CurrentCatalogEpoch)
	{
		FailedWaveCandidates.Reset();
		FailedWaveCandidateCatalogEpoch = CurrentCatalogEpoch;
	}
	FMattekarRenditionAssetResolution Resolution;
	const TSet<FString>* Excluded = FailedWaveCandidates.Find(static_cast<int32>(Did));
	if (RenditionSubsystem != nullptr && RenditionSubsystem->ResolveAcPortalWave(
			Did, Requested, Resolution, Excluded) &&
		Resolution.ExpectedClass == TEXT("/Script/Engine.SoundWave") &&
		Resolution.EffectiveRendition != EMattekarRenditionChoiceV1::Classic)
	{
		OutPath = FSoftObjectPath(Resolution.ObjectPath);
		OutCandidateIdentity = Resolution.ProviderCandidateId;
		OutCatalogEpoch = Resolution.CatalogEpoch;
		bOutCatalogCandidate = OutPath.IsValid();
		if (bOutCatalogCandidate) { return true; }
	}
	return false;
}

void UAcAudioDomain::ConfigureRuntimeSoundArchive()
{
	bRuntimeSoundReady = false;
	bRuntimeSoundProvenanceLocalSet = false;
	bRuntimeSoundCookless = false;
	RuntimeSoundArchive.Reset();
	RuntimeSoundArchivePackContentId.Reset();
	RuntimeSoundArchiveSha256.Reset();
	RuntimeSoundArchiveRelativePath.Reset();
	RuntimeSoundArchiveBytes = 0;
	FailedRuntimeWaveRoutes.Reset();
	RuntimeResidentWaves.Reset();
	RetailWaveActiveLevelDb.Reset();
	RuntimeSoundBudgetBytes = MAX_uint64;
	FString BudgetText;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeContentBudgetBytes="), BudgetText))
	{
		RuntimeSoundBudgetBytes = FCString::Strtoui64(*BudgetText, nullptr, 10);
	}
	RuntimeSoundBudgetRemaining = RuntimeSoundBudgetBytes;

	// Cookless is a property of the accepted Local SET (a ZERO-CONTAINER install), NOT of whether the
	// archive loads or how it was configured. Determine it up front from the bootstrap snapshot so that
	// even a cookless set with a missing/unreadable archive -- or an explicit -AcRuntimeSoundArchive=
	// override -- still suppresses the (nonexistent) cooked fallback and lets the deferred prewarm
	// watchdog fail closed loudly, instead of silently falling through to dead cooked loads and hanging
	// readiness. IsCookless() judges by container count (0 = cookless), so it holds for a freshly
	// accepted cookless set AND a recovered zero-container backup (a recovery state, not AcceptedCookless)
	// alike; a hybrid Mounted set (ships cooked paks) is not cookless and keeps the cooked fallback.
	bRuntimeSoundCookless = FMattekarContentBootstrap::GetSnapshot().IsCookless();

	// The gate configures the archive by command line; a live install resolves the conventional loose
	// corpus. An explicit -AcRuntimeSoundArchive= override is trusted as-mounted (it may hold
	// different bytes than the accepted Local set's like-named artifact), so it never inherits
	// installed-set provenance; absent an override the runtime route resolves the shared loose corpus
	// (which ResolveLooseArtifact returns only when an accepted Local set admits it).
	FString ArchivePath;
	FString Override;
	bool bArchiveOverride = false;
	if (FParse::Value(FCommandLine::Get(), TEXT("AcRuntimeSoundArchive="), Override) &&
		!Override.IsEmpty())
	{
		ArchivePath = Override;
		bArchiveOverride = true;
	}
	else
	{
		ArchivePath = AcUtil::AcLooseArtifactPath(TEXT("runtime-sounds.accontent"));
	}
	if (ArchivePath.IsEmpty())
	{
		return;
	}
	FString Error;
	TSharedPtr<FAcRuntimeContentArchive, ESPMode::ThreadSafe> Archive =
		FAcRuntimeContentArchive::Load(ArchivePath, Error);
	if (!Archive.IsValid())
	{
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] ADR0033 runtime sound archive rejected: %s"), *Error);
		return;
	}
	// Milestone C: prefer installed-set provenance -- an accepted Local set that lists the sound corpus
	// binds the exact-artifact record to the Local content id and the recorded artifact hash, exactly
	// as the skeletal representative route does. Absent an accepted Local set (the command-line gate)
	// or under an explicit override, fall back to self-contained provenance derived from the configured
	// archive file bytes.
	const FString SetRelativePath =
		FString(TEXT("AcAssets/")) + FPaths::GetCleanFilename(ArchivePath);
	const FMattekarLocalBootstrapSnapshot& Snapshot = FMattekarContentBootstrap::GetSnapshot();
	const FMattekarLocalLooseArtifactSnapshot* Artifact =
		bArchiveOverride ? nullptr : Snapshot.FindLooseArtifact(SetRelativePath);
	TArray<uint8> ContentId;
	TArray<uint8> ArtifactSha;
	if (!bArchiveOverride && Snapshot.HasAcceptedLocal() && Artifact != nullptr &&
		Artifact->Bytes != 0 &&
		DecodeSoundHexDigest(Snapshot.ContentId, ContentId) &&
		DecodeSoundHexDigest(Artifact->Sha256, ArtifactSha))
	{
		RuntimeSoundArchivePackContentId = MoveTemp(ContentId);
		RuntimeSoundArchiveSha256 = MoveTemp(ArtifactSha);
		RuntimeSoundArchiveRelativePath = Artifact->SetRelativePath;
		RuntimeSoundArchiveBytes = Artifact->Bytes;
		RuntimeSoundArchive = Archive;
		bRuntimeSoundReady = true;
		bRuntimeSoundProvenanceLocalSet = true;
		// bRuntimeSoundCookless was already derived from the bootstrap state above (AcceptedCookless),
		// independent of this successful archive bind.
		UE_LOG(LogAcAudio, Log,
			TEXT("[audio] ADR0033 runtime sound route bound to Local set %s (%s, %d records, cookless=%d)"),
			*Snapshot.ContentId, *SetRelativePath, Archive->GetRecordCount(),
			bRuntimeSoundCookless ? 1 : 0);
		return;
	}
	TArray<uint8> ArchiveFileBytes;
	if (!FFileHelper::LoadFileToArray(ArchiveFileBytes, *ArchivePath) || ArchiveFileBytes.Num() == 0)
	{
		UE_LOG(LogAcAudio, Warning,
			TEXT("[audio] ADR0033 runtime sound archive unreadable for provenance: %s"), *ArchivePath);
		return;
	}
	uint8 Digest[SHA256_DIGEST_LENGTH] = {};
	SHA256(ArchiveFileBytes.GetData(), static_cast<size_t>(ArchiveFileBytes.Num()), Digest);
	RuntimeSoundArchivePackContentId.Append(Digest, SHA256_DIGEST_LENGTH);
	RuntimeSoundArchiveSha256.Append(Digest, SHA256_DIGEST_LENGTH);
	RuntimeSoundArchiveRelativePath = FPaths::GetCleanFilename(ArchivePath);
	RuntimeSoundArchiveBytes = static_cast<uint64>(ArchiveFileBytes.Num());
	RuntimeSoundArchive = Archive;
	bRuntimeSoundReady = true;
	UE_LOG(LogAcAudio, Log,
		TEXT("[audio] ADR0033 runtime sound route ready: %s (%llu bytes, %d records)"),
		*RuntimeSoundArchiveRelativePath, RuntimeSoundArchiveBytes, Archive->GetRecordCount());
}

void UAcAudioDomain::RecordFailedRuntimeWaveRoute(int32 Did, const FString& RouteId, uint8 Reason)
{
	if (!RouteId.IsEmpty())
	{
		FAcFailedRuntimeWaveRoute& Entry = FailedRuntimeWaveRoutes.FindOrAdd(Did);
		Entry.RouteId = RouteId;
		Entry.Reason = Reason;
	}
	++RuntimeWavesRetreated;
}

UAcRuntimeSoundWave* UAcAudioDomain::ResolveRuntimeWaveArchive(
	uint32 Did, EMattekarRenditionChoiceV1 Requested,
	FMattekarRenditionAssetResolution& OutResolution)
{
	OutResolution = {};
	if (!bRuntimeSoundReady || !RuntimeSoundArchive.IsValid() || RenditionSubsystem == nullptr ||
		!RenditionParticipant.IsValid())
	{
		return nullptr;
	}
	FMattekarExactArchiveArtifactV1 Artifact;
	Artifact.PackContentId.Append(RuntimeSoundArchivePackContentId);
	Artifact.Sha256.Append(RuntimeSoundArchiveSha256);
	Artifact.PackRole = static_cast<uint8>(EMattekarRenditionPackRole::Local);
	Artifact.SetRelativePath = RuntimeSoundArchiveRelativePath;
	Artifact.Bytes = RuntimeSoundArchiveBytes;

	TSet<FString> Unavailable;
	EMattekarRepresentationFallbackReason UnavailReason =
		EMattekarRepresentationFallbackReason::TransactionUnavailable;
	if (const FAcFailedRuntimeWaveRoute* Failed = FailedRuntimeWaveRoutes.Find(static_cast<int32>(Did)))
	{
		Unavailable.Add(Failed->RouteId);
		UnavailReason = static_cast<EMattekarRepresentationFallbackReason>(Failed->Reason);
	}
	if (!RenditionSubsystem->ResolveRuntimeWave(
			Did, Artifact, RenditionParticipant->GetParticipantId(), Requested, OutResolution,
			Unavailable.Num() > 0 ? &Unavailable : nullptr, UnavailReason))
	{
		return nullptr;
	}
	if (OutResolution.PlannedRepresentation != EMattekarRepresentationKind::RuntimeArchive)
	{
		// Cooked/terminal: OutResolution.RepresentationReason carries the typed reason (including the
		// budget/construction retreat surfaced on the recursive re-resolve below).
		return nullptr;
	}
	// Runtime route selected. Byte-budget gate: retreat with the typed budget reason when the record
	// does not fit the remaining budget, then re-resolve so the plan reason becomes the retreat.
	FString Error;
	uint64 StoredBytes = 0;
	if (!RuntimeSoundArchive->GetPayloadBytes(EAcRuntimeContentKind::Sound, Did, 0, StoredBytes, Error))
	{
		RecordFailedRuntimeWaveRoute(static_cast<int32>(Did), OutResolution.RepresentationRouteId,
			static_cast<uint8>(EMattekarRepresentationFallbackReason::RuntimeArchiveUnavailable));
		return ResolveRuntimeWaveArchive(Did, Requested, OutResolution);
	}
	if (StoredBytes > RuntimeSoundBudgetRemaining)
	{
		RecordFailedRuntimeWaveRoute(static_cast<int32>(Did), OutResolution.RepresentationRouteId,
			static_cast<uint8>(EMattekarRepresentationFallbackReason::RuntimeBudgetPressure));
		return ResolveRuntimeWaveArchive(Did, Requested, OutResolution);
	}
	TArray<uint8> Payload;
	if (!RuntimeSoundArchive->Read(EAcRuntimeContentKind::Sound, Did, 0, Payload, Error))
	{
		RecordFailedRuntimeWaveRoute(static_cast<int32>(Did), OutResolution.RepresentationRouteId,
			static_cast<uint8>(EMattekarRepresentationFallbackReason::RuntimeArchiveUnavailable));
		return ResolveRuntimeWaveArchive(Did, Requested, OutResolution);
	}
	FAcRuntimeSoundData Data;
	if (!FAcRuntimeSound::Decode(Payload, Data, Error) || Data.WaveId != Did)
	{
		RecordFailedRuntimeWaveRoute(static_cast<int32>(Did), OutResolution.RepresentationRouteId,
			static_cast<uint8>(EMattekarRepresentationFallbackReason::RuntimeConstructionFailure));
		return ResolveRuntimeWaveArchive(Did, Requested, OutResolution);
	}
	UAcRuntimeSoundWave* Wave = NewObject<UAcRuntimeSoundWave>(this);
	Wave->InitializeFromRuntimeData(Data);
	// One pass over PCM already in memory (the whole corpus is about 58 MB, built during the prewarm).
	RetailWaveActiveLevelDb.Add(static_cast<int32>(Did),
		AcAudioLoudness::MeasureActiveLevelDb(Data.Pcm, Data.NumChannels, Data.SampleRate));
	RuntimeSoundBudgetRemaining -= StoredBytes;
	++RuntimeWavesBuilt;
	return Wave;
}

USoundWave* UAcAudioDomain::EnsureRuntimeWaveResident(uint32 Did)
{
	// Build (or return the already-resident) runtime source wave for a DID served by the zero-cook
	// ACWV sound archive. Shared by the live ResolveSound playback path and the rendition participant's
	// Prepare staging so a cookless build renders AND stages the same rendition-independent
	// UAcRuntimeSoundWave rather than a cooked SoundWave uasset absent from disk. Unlike ResolveSound it
	// never early-outs on an active rendition transition (the participant stages mid-transaction).
	// Runtime waves live in RuntimeResidentWaves (strong-ref, GC-safe), persist across every transition,
	// and are charged to the byte budget exactly once (a resident hit rebuilds/re-charges nothing).
	const int32 Key = static_cast<int32>(Did);
	if (!bRuntimeSoundReady || MissingDids.Contains(Key))
	{
		return nullptr;
	}
	if (const TObjectPtr<USoundWave>* Resident = RuntimeResidentWaves.Find(Key))
	{
		if (Resident->Get() != nullptr) { return Resident->Get(); }
		RuntimeResidentWaves.Remove(Key); // reclaimed (the strong ref should prevent this) -- rebuild
	}
	FMattekarRenditionAssetResolution RuntimeResolution;
	if (UAcRuntimeSoundWave* Runtime = ResolveRuntimeWaveArchive(
			Did, EMattekarRenditionChoiceV1::Classic, RuntimeResolution))
	{
		RuntimeResidentWaves.Add(Key, Runtime);
		return Runtime;
	}
	// The runtime archive is the sole Classic source. A miss may be transient while the Local route
	// publishes, so leave it retryable for deferred registry prewarm instead of latching a dead cooked arm.
	return nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS
bool UAcAudioDomain::ResolveRuntimeSoundForProof(
	uint32 Did, FMattekarRenditionAssetResolution& OutResolution,
	bool& bOutRuntimeBuilt, bool& bOutLiveRuntime, bool& bOutLiveMissing)
{
	bOutRuntimeBuilt = false;
	bOutLiveRuntime = false;
	bOutLiveMissing = false;
	const int32 Key = static_cast<int32>(Did);
	// Clear any residency/failure/budget state for this DID so each drive starts from a clean slate.
	auto ResetForProof = [this, Key]()
	{
		FailedRuntimeWaveRoutes.Remove(Key);
		RuntimeResidentWaves.Remove(Key);
		PrewarmedWaves.Remove(Key);
		WaveCandidateIdentities.Remove(Key);
		WaveCatalogEpochs.Remove(Key);
		MissingDids.Remove(Key);
		RuntimeSoundBudgetRemaining = RuntimeSoundBudgetBytes;
	};
	// Direct resolver + build attempt.
	ResetForProof();
	UAcRuntimeSoundWave* Runtime =
		ResolveRuntimeWaveArchive(Did, EMattekarRenditionChoiceV1::Classic, OutResolution);
	bOutRuntimeBuilt = Runtime != nullptr;
	// Always drive the live production path (ResolveSound), so BOTH expectations are exercised: the
	// runtime case asserts the live path returns the runtime wave, and the budget case asserts the
	// single runtime route terminates missing instead of falling through to a cooked Classic package.
	ResetForProof();
	USoundWave* Live = ResolveSound(Did);
	bOutLiveRuntime = Cast<UAcRuntimeSoundWave>(Live) != nullptr;
	bOutLiveMissing = Live == nullptr;
	return true;
}
#endif
