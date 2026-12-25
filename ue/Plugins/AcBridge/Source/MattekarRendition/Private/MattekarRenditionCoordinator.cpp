#include "MattekarRenditionSubsystem.h"
#include "MattekarContentBootstrap.h"

#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"
#include "SceneManagement.h"
#include "MattekarRenditionSubsystemInternal.h"

namespace
{
	constexpr uint8 SyntheticClassicMask = 0x01;

	FString MakePlanIdentity(
		const FMattekarRenditionPrepareContext& Context)
	{
		FString RequestDigits;
		RequestDigits.Reserve(MattekarRenditionSubsystemInternal::FamilyCount);
		for (int32 Index = 0; Index < MattekarRenditionSubsystemInternal::FamilyCount; ++Index)
		{
			RequestDigits.AppendChar(static_cast<TCHAR>('0' +
				static_cast<uint8>(Context.Request.Families[Index])));
		}
		return FString::Printf(TEXT("synthetic-classic-v1:e%llu:g%llu:a%d:r%s"),
			Context.CatalogEpoch, Context.ProposedGeneration,
			Context.AttemptIndex, *RequestDigits);
	}

	const TCHAR* ChoiceName(EMattekarRenditionChoiceV1 Choice)
	{
		switch (Choice)
		{
		case EMattekarRenditionChoiceV1::Restored: return TEXT("Restored");
		case EMattekarRenditionChoiceV1::Remastered: return TEXT("Remastered");
		default: return TEXT("Classic");
		}
	}

	const TCHAR* FamilyName(EMattekarRenditionFamily Family)
	{
		switch (Family)
		{
		case EMattekarRenditionFamily::WorldArt: return TEXT("WorldArt");
		case EMattekarRenditionFamily::Characters: return TEXT("Characters");
		case EMattekarRenditionFamily::Animation: return TEXT("Animation");
		case EMattekarRenditionFamily::Effects: return TEXT("Effects");
		case EMattekarRenditionFamily::InterfaceArt: return TEXT("InterfaceArt");
		case EMattekarRenditionFamily::AudioSources: return TEXT("AudioSources");
		case EMattekarRenditionFamily::Environment: return TEXT("Environment");
		case EMattekarRenditionFamily::Water: return TEXT("Water");
		default: return TEXT("Unknown");
		}
	}

	// One line per transaction naming each family's requested -> effective resolution. This is the
	// answer to "why did World Art come up Classic?" (issue #1542): the downgrade, when there is one,
	// is the available mask, not a participant, and only this line shows both sides together.
	FString DescribeFamilyResolution(const TArray<FMattekarRenditionFamilyStatus>& Families)
	{
		FString Text;
		for (const FMattekarRenditionFamilyStatus& Family : Families)
		{
			if (!Text.IsEmpty()) { Text += TEXT(" "); }
			Text += FString::Printf(TEXT("%s=%s->%s(mask=0x%02x%s%s)"),
				FamilyName(Family.Family), ChoiceName(Family.Requested),
				ChoiceName(Family.Effective), Family.AvailableMask,
				Family.FallbackReason.IsNone() ? TEXT("") : TEXT(","),
				Family.FallbackReason.IsNone() ? TEXT("") : *Family.FallbackReason.ToString());
		}
		return Text;
	}
}

FMattekarRenditionRequestVector::FMattekarRenditionRequestVector()
{
	Families.Init(EMattekarRenditionChoiceV1::Classic, MattekarRenditionSubsystemInternal::FamilyCount);
}

FMattekarRenditionRequestVector FMattekarRenditionRequestVector::Uniform(
	EMattekarRenditionChoiceV1 Choice)
{
	FMattekarRenditionRequestVector Result;
	if (MattekarRenditionSubsystemInternal::IsChoiceValid(Choice))
	{
		Result.Families.Init(Choice, MattekarRenditionSubsystemInternal::FamilyCount);
	}
	return Result;
}

bool FMattekarRenditionRequestVector::Set(
	EMattekarRenditionFamily Family,
	EMattekarRenditionChoiceV1 Choice)
{
	const int32 Index = static_cast<int32>(Family);
	if (Index < 0 || Index >= MattekarRenditionSubsystemInternal::FamilyCount || !MattekarRenditionSubsystemInternal::IsChoiceValid(Choice))
	{
		return false;
	}
	if (Families.Num() != MattekarRenditionSubsystemInternal::FamilyCount)
	{
		Families.Init(EMattekarRenditionChoiceV1::Classic, MattekarRenditionSubsystemInternal::FamilyCount);
	}
	Families[Index] = Choice;
	return true;
}

EMattekarRenditionChoiceV1 FMattekarRenditionRequestVector::Get(
	EMattekarRenditionFamily Family) const
{
	const int32 Index = static_cast<int32>(Family);
	return Families.IsValidIndex(Index) && MattekarRenditionSubsystemInternal::IsChoiceValid(Families[Index])
		? Families[Index] : EMattekarRenditionChoiceV1::Classic;
}

bool FMattekarRenditionRequestVector::IsValid() const
{
	if (Families.Num() != MattekarRenditionSubsystemInternal::FamilyCount)
	{
		return false;
	}
	for (EMattekarRenditionChoiceV1 Choice : Families)
	{
		if (!MattekarRenditionSubsystemInternal::IsChoiceValid(Choice))
		{
			return false;
		}
	}
	return true;
}

bool FMattekarRenditionRequestVector::operator==(
	const FMattekarRenditionRequestVector& Other) const
{
	return Families == Other.Families;
}

struct FMattekarRenditionCoordinator::FImpl
{
	enum class ETerminal : uint8
	{
		Pending,
		Ready,
		Failed
	};

	struct FAttemptParticipant
	{
		FName Id;
		TSharedPtr<IMattekarRenditionParticipant> Participant;
		ETerminal Terminal = ETerminal::Pending;
		TSharedPtr<const FMattekarRenditionPreparedHandle> Handle;
		FMattekarRenditionPrepareContext PrepareContext;
		uint8 FamilyMask = 0;
		FName SnapshotFailure;
		FName Failure;
		bool bAbortAcknowledged = false;
	};

	TMap<FName, TSharedPtr<IMattekarRenditionParticipant>> Registered;
	TMap<FName, EMattekarRenditionServiceCapability> RegisteredCapabilities;
	TArray<FAttemptParticipant> AttemptParticipants;
	FMattekarRenditionStatusSnapshot Status;
	FMattekarRenditionRequestVector Requested;
	FMattekarRenditionPrepareContext Context;
	FMattekarRenditionRequestVector QueuedRequest;
	EMattekarRenditionCause QueuedCause = EMattekarRenditionCause::None;
	uint64 NextToken = 1;
	uint64 NextGeneration = 2;
	uint64 BeginFrameNumber = 0;
	uint64 RetiringReleaseFrame = 0;
	double AbortDeadlineSeconds = 0.0;
	double QueuedAtSeconds = 0.0;
	double PrepareStartedSeconds = 0.0;
	bool bDispatchingPrepare = false;
	bool bDispatchingAbort = false;
	bool bDispatchingCommit = false;
	bool bBuildingSnapshot = false;
	bool bDeferredAbort = false;
	bool bReplacementQueued = false;
	bool bAbortForFallback = false;
	// A transaction whose prepare ran past the deadline retries the same request once
	// before retaining the previous generation (#4069): a deadline missed during a
	// transient stall (a cold load, an editor asset rebuild) must not leave the session
	// without that presentation until the player re-applies it.
	bool bPrepareTimedOut = false;
	bool bTimeoutRetryStarted = false;
	bool bRequestInitialized = false;
	bool bEnvironmentPresentationDemand = true;
	// ADR 0031: dedicated water is the second global per-family presentation (alongside ADR 0030
	// biome/Environment). Its effective rendition is elevated from the water family available mask
	// only while water presentation is demanded (water quality != Off), mirroring the Environment
	// demand gate below. Without this the Water family never leaves Classic and dedicated water can
	// never activate through a transition, regardless of an admitted water provider.
	bool bWaterPresentationDemand = true;
	// ADR 0027 P3-A: World Art (terrain ground) is the third global per-family presentation
	// (alongside Environment biome and Water). Its effective rendition is elevated from the
	// World Art available mask while demanded. World Art has no Off quality tier, so it is
	// always demanded (like Water); the gate that actually decides Restored-vs-Classic is the
	// available mask (a Restored World Art provider admitted) plus the World Art request.
	bool bWorldArtPresentationDemand = true;
	bool bTerminalCallbackBoundExceeded = false;
	FString DeferredAbortReason;
	TSharedPtr<uint8> CallbackLifetime = MakeShared<uint8>(0);
	uint8 AvailableMasks[MattekarRenditionSubsystemInternal::FamilyCount] = {
		SyntheticClassicMask, SyntheticClassicMask, SyntheticClassicMask, SyntheticClassicMask,
		SyntheticClassicMask, SyntheticClassicMask, SyntheticClassicMask, SyntheticClassicMask,
	};

	FImpl()
	{
		SetFamilyStatus(FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic));
		Status.PlanIdentity = TEXT("synthetic-classic-v1:e1:g1:a0:r00000000");
	}

	~FImpl()
	{
		CallbackLifetime.Reset();
	}

	void SetFamilyStatus(const FMattekarRenditionRequestVector& Request)
	{
		Status.Families.Reset(MattekarRenditionSubsystemInternal::FamilyCount);
		for (int32 Index = 0; Index < MattekarRenditionSubsystemInternal::FamilyCount; ++Index)
		{
			FMattekarRenditionFamilyStatus& Family = Status.Families.AddDefaulted_GetRef();
			Family.Family = static_cast<EMattekarRenditionFamily>(Index);
			Family.Requested = Request.Get(Family.Family);
			Family.AvailableMask = AvailableMasks[Index];
			Family.Effective = EMattekarRenditionChoiceV1::Classic;
			Family.FallbackReason = TEXT("SyntheticClassicNoOp");
			// Environment (ADR 0030 biome), Water (ADR 0031 dedicated water), and World Art
			// (ADR 0027 P3-A terrain ground) are the global per-family presentations whose
			// effective rendition is elevated here from the family's available mask, gated by a
			// presentation demand. Every other family resolves per-object (e.g. per-Setup
			// character presentation) and stays Classic at this global stage. Demand off reads
			// QualityOff and stays Classic even when the request is non-Classic.
			const bool bGlobalPresentationFamily =
				Family.Family == EMattekarRenditionFamily::Environment ||
				Family.Family == EMattekarRenditionFamily::Water ||
				Family.Family == EMattekarRenditionFamily::WorldArt;
			bool bPresentationDemand = bEnvironmentPresentationDemand;
			if (Family.Family == EMattekarRenditionFamily::Water)
			{
				bPresentationDemand = bWaterPresentationDemand;
			}
			else if (Family.Family == EMattekarRenditionFamily::WorldArt)
			{
				bPresentationDemand = bWorldArtPresentationDemand;
			}
			if (bGlobalPresentationFamily && !bPresentationDemand)
			{
				Family.FallbackReason = TEXT("QualityOff");
			}
			else if (bGlobalPresentationFamily && bPresentationDemand)
			{
				for (int32 Choice = static_cast<int32>(Family.Requested); Choice >= 0; --Choice)
				{
					if ((Family.AvailableMask & (1u << Choice)) != 0)
					{
						Family.Effective = static_cast<EMattekarRenditionChoiceV1>(Choice);
						Family.FallbackReason = Family.Effective == Family.Requested
							? NAME_None : FName(TEXT("RequestedUnavailableDownwardFallback"));
						break;
					}
				}
			}
		}
	}

	bool IsActive() const
	{
		return bBuildingSnapshot ||
			Status.State == EMattekarRenditionTransitionState::Preparing ||
			Status.State == EMattekarRenditionTransitionState::WaitingForAbort ||
			Status.State == EMattekarRenditionTransitionState::ReadyToCommit;
	}

	FAttemptParticipant* FindAttempt(FName Id)
	{
		return AttemptParticipants.FindByPredicate(
			[Id](const FAttemptParticipant& Entry) { return Entry.Id == Id; });
	}

	bool CountCallback()
	{
		if (Status.TerminalCallbacks <=
			FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction)
		{
			++Status.TerminalCallbacks;
		}
		if (Status.TerminalCallbacks >
			FMattekarRenditionP1Limits::MaxTerminalCallbacksPerTransaction)
		{
			bTerminalCallbackBoundExceeded = true;
			if (Status.State == EMattekarRenditionTransitionState::WaitingForAbort)
			{
				Status.State = EMattekarRenditionTransitionState::AbortUnresponsive;
				Status.FailureReason = TEXT("TerminalCallbackBoundExceededDuringAbort");
				Status.ParticipantCount = Registered.Num();
				bReplacementQueued = false;
			}
			else if (bDispatchingPrepare)
			{
				bDeferredAbort = true;
				DeferredAbortReason = TEXT("TerminalCallbackBoundExceeded");
			}
			else
			{
				BeginAbort(false, FPlatformTime::Seconds(),
					TEXT("TerminalCallbackBoundExceeded"));
			}
			return false;
		}
		return true;
	}

	void CountStaleCallback()
	{
		if (Status.StaleCallbacks < MAX_int32)
		{
			++Status.StaleCallbacks;
		}
	}

	void ReportReady(
		FName Id,
		uint64 Token,
		uint64 Generation,
		uint64 CatalogEpoch,
		int32 AttemptIndex,
		TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
	{
		FAttemptParticipant* Entry = FindAttempt(Id);
		if (Token != Status.TransactionToken || Generation != Context.ProposedGeneration ||
			CatalogEpoch != Context.CatalogEpoch || AttemptIndex != Status.AttemptIndex ||
			Entry == nullptr || Status.State != EMattekarRenditionTransitionState::Preparing)
		{
			CountStaleCallback();
			return;
		}
		if (!CountCallback())
		{
			return;
		}
		if (Entry->Terminal != ETerminal::Pending)
		{
			++Status.DuplicateTerminalCallbacks;
			return;
		}
		if (!Handle.IsValid() || Handle->AccountedBytes < 0 ||
			Handle->AccountedBytes > FMattekarRenditionP1Limits::MaxPreparedHandleBytes)
		{
			Entry->Terminal = ETerminal::Failed;
			Entry->Failure = TEXT("PreparedHandleBound");
		}
		else
		{
			Entry->Terminal = ETerminal::Ready;
			Entry->Handle = MoveTemp(Handle);
		}
		if (!bDispatchingPrepare)
		{
			EvaluateTerminals(FPlatformTime::Seconds());
		}
	}

	void ReportFailed(
		FName Id,
		uint64 Token,
		uint64 Generation,
		uint64 CatalogEpoch,
		int32 AttemptIndex,
		FName Failure)
	{
		FAttemptParticipant* Entry = FindAttempt(Id);
		if (Token != Status.TransactionToken || Generation != Context.ProposedGeneration ||
			CatalogEpoch != Context.CatalogEpoch || AttemptIndex != Status.AttemptIndex ||
			Entry == nullptr || Status.State != EMattekarRenditionTransitionState::Preparing)
		{
			CountStaleCallback();
			return;
		}
		if (!CountCallback())
		{
			return;
		}
		if (Entry->Terminal != ETerminal::Pending)
		{
			++Status.DuplicateTerminalCallbacks;
			return;
		}
		Entry->Terminal = ETerminal::Failed;
		Entry->Failure = Failure.IsNone() ? FName(TEXT("ParticipantFailed")) : Failure;
		if (!bDispatchingPrepare)
		{
			EvaluateTerminals(FPlatformTime::Seconds());
		}
	}

	void StartAttempt(double NowSeconds)
	{
		PrepareStartedSeconds = FPlatformTime::Seconds();
		bDeferredAbort = false;
		DeferredAbortReason.Reset();
		Status.State = EMattekarRenditionTransitionState::Preparing;
		Status.FailureReason.Reset();
		Context.AttemptIndex = Status.AttemptIndex;
		Status.PlanIdentity = MakePlanIdentity(Context);
		Status.ParticipantCount = AttemptParticipants.Num();
		bDispatchingPrepare = true;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			Entry.Terminal = Entry.SnapshotFailure.IsNone()
				? ETerminal::Pending : ETerminal::Failed;
			Entry.Handle.Reset();
			Entry.Failure = Entry.SnapshotFailure;
			Entry.bAbortAcknowledged = false;
			Entry.PrepareContext.AttemptIndex = Context.AttemptIndex;
		}
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			if (Entry.Terminal != ETerminal::Pending)
			{
				continue;
			}
			const FName Id = Entry.Id;
			const uint64 Token = Status.TransactionToken;
			const uint64 Generation = Context.ProposedGeneration;
			const uint64 CatalogEpoch = Context.CatalogEpoch;
			const int32 AttemptIndex = Status.AttemptIndex;
			const TWeakPtr<uint8> WeakLifetime = CallbackLifetime;
			Entry.Participant->Prepare(Entry.PrepareContext,
				[this, WeakLifetime, Id, Token, Generation, CatalogEpoch, AttemptIndex](
					TSharedPtr<const FMattekarRenditionPreparedHandle> Handle)
				{
					const TSharedPtr<uint8> Lifetime = WeakLifetime.Pin();
					if (!Lifetime.IsValid())
					{
						return;
					}
					ReportReady(Id, Token, Generation, CatalogEpoch,
						AttemptIndex, MoveTemp(Handle));
				},
				[this, WeakLifetime, Id, Token, Generation, CatalogEpoch, AttemptIndex](
					FName Failure)
				{
					const TSharedPtr<uint8> Lifetime = WeakLifetime.Pin();
					if (!Lifetime.IsValid())
					{
						return;
					}
					ReportFailed(Id, Token, Generation, CatalogEpoch,
						AttemptIndex, Failure);
				});
		}
		bDispatchingPrepare = false;
		if (bDeferredAbort)
		{
			bDeferredAbort = false;
			BeginAbort(false, NowSeconds, DeferredAbortReason);
		}
		else
		{
			EvaluateTerminals(NowSeconds);
		}
	}

	void StartTransaction(
		const FMattekarRenditionRequestVector& Request,
		EMattekarRenditionCause Cause,
		double NowSeconds,
		bool bTimeoutRetry = false)
	{
		bPrepareTimedOut = false;
		bTimeoutRetryStarted = bTimeoutRetry;
		Requested = Request;
		SetFamilyStatus(Request);
		Status.TransactionToken = NextToken++;
		Status.Cause = Cause;
		Status.RequestedGeneration = NextGeneration++;
		Status.AttemptIndex = 0;
		Status.TerminalCallbacks = 0;
		Status.DuplicateTerminalCallbacks = 0;
		Status.StaleCallbacks = 0;
		bTerminalCallbackBoundExceeded = false;
		Context.CatalogEpoch = Status.CatalogEpoch;
		Context.TransactionToken = Status.TransactionToken;
		Context.ProposedGeneration = Status.RequestedGeneration;
		Context.PreviousGeneration = Status.CommittedGeneration;
		Context.AttemptIndex = 0;
		Context.Cause = Cause;
		Context.DeadlineSeconds = NowSeconds +
			FMattekarRenditionP1Limits::PrepareDeadlineSeconds;
		Context.Request = Request;
		Context.ProposedEffective = FMattekarRenditionRequestVector::Uniform(
			EMattekarRenditionChoiceV1::Classic);
		for (const FMattekarRenditionFamilyStatus& Family : Status.Families)
		{
			Context.ProposedEffective.Set(Family.Family, Family.Effective);
		}
		UE_LOG(LogMattekarRendition, Display,
			TEXT("Rendition transaction gen=%llu epoch=%llu cause=0x%02x: %s"),
			Context.ProposedGeneration, Context.CatalogEpoch,
			static_cast<uint8>(Cause), *DescribeFamilyResolution(Status.Families));
		AttemptParticipants.Reset(Registered.Num());
		TArray<FName> Ids;
		Registered.GetKeys(Ids);
		Ids.Sort(FNameLexicalLess());
		for (FName Id : Ids)
		{
			FAttemptParticipant& Entry = AttemptParticipants.AddDefaulted_GetRef();
			Entry.Id = Id;
			Entry.Participant = Registered.FindChecked(Id);
		}
		bBuildingSnapshot = true;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			Entry.FamilyMask = Entry.Participant->GetFamilyMask();
			Entry.PrepareContext = Context;
			Entry.Participant->GetResidentKeys(Entry.PrepareContext.ResidentKeys);
			Entry.PrepareContext.ResidentKeys.Sort();
			for (int32 KeyIndex = Entry.PrepareContext.ResidentKeys.Num() - 1;
				KeyIndex > 0; --KeyIndex)
			{
				if (Entry.PrepareContext.ResidentKeys[KeyIndex] ==
					Entry.PrepareContext.ResidentKeys[KeyIndex - 1])
				{
					Entry.PrepareContext.ResidentKeys.RemoveAt(KeyIndex);
				}
			}
			if (Entry.FamilyMask == 0 ||
				Entry.PrepareContext.ResidentKeys.Num() >
					FMattekarRenditionP1Limits::MaxResidentKeysPerParticipant ||
				!Entry.Participant->CaptureContinuity(
					Entry.PrepareContext.ContinuitySnapshot) ||
				Entry.PrepareContext.ContinuitySnapshot.Num() >
					FMattekarRenditionP1Limits::MaxContinuityBytes)
			{
				Entry.SnapshotFailure = TEXT("ParticipantSnapshotBound");
			}
		}
		bBuildingSnapshot = false;
		Status.ParticipantCount = AttemptParticipants.Num();
		if (bReplacementQueued)
		{
			bReplacementQueued = false;
			StartTransaction(QueuedRequest, QueuedCause, QueuedAtSeconds);
			return;
		}
		StartAttempt(NowSeconds);
	}

	void ReportAbortAck(
		FName Id,
		uint64 Token,
		uint64 Generation,
		uint64 CatalogEpoch,
		int32 AttemptIndex,
		double NowSeconds)
	{
		FAttemptParticipant* Entry = FindAttempt(Id);
		if (Token != Status.TransactionToken || Generation != Context.ProposedGeneration ||
			CatalogEpoch != Context.CatalogEpoch || AttemptIndex != Status.AttemptIndex ||
			Entry == nullptr || Status.State != EMattekarRenditionTransitionState::WaitingForAbort)
		{
			CountStaleCallback();
			return;
		}
		if (!bTerminalCallbackBoundExceeded && !CountCallback())
		{
			return;
		}
		if (Entry->bAbortAcknowledged)
		{
			++Status.DuplicateTerminalCallbacks;
			return;
		}
		Entry->bAbortAcknowledged = true;
		if (!bDispatchingAbort)
		{
			EvaluateAbort(NowSeconds);
		}
	}

	void BeginAbort(bool bForFallback, double NowSeconds, const FString& FailureReason)
	{
		Status.State = EMattekarRenditionTransitionState::WaitingForAbort;
		Status.FailureReason = FailureReason;
		AbortDeadlineSeconds = NowSeconds +
			FMattekarRenditionP1Limits::AbortAckDeadlineSeconds;
		bAbortForFallback = bForFallback;
		bDispatchingAbort = true;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			const FName Id = Entry.Id;
			const uint64 Token = Status.TransactionToken;
			const uint64 Generation = Entry.PrepareContext.ProposedGeneration;
			const uint64 CatalogEpoch = Entry.PrepareContext.CatalogEpoch;
			const int32 AttemptIndex = Status.AttemptIndex;
			const TWeakPtr<uint8> WeakLifetime = CallbackLifetime;
			// Every started Prepare owns participant-local state, including a pending
			// async operation or an invalid/oversized Ready result with no accepted handle.
			// Abort-with-null is therefore mandatory and is covered by the same deadline.
			Entry.Participant->Abort(Entry.PrepareContext, Entry.Handle,
				[this, WeakLifetime, Id, Token, Generation, CatalogEpoch, AttemptIndex]()
				{
					const TSharedPtr<uint8> Lifetime = WeakLifetime.Pin();
					if (!Lifetime.IsValid())
					{
						return;
					}
					ReportAbortAck(Id, Token, Generation, CatalogEpoch,
						AttemptIndex, FPlatformTime::Seconds());
				});
		}
		bDispatchingAbort = false;
		EvaluateAbort(NowSeconds);
	}

	void EvaluateTerminals(double NowSeconds)
	{
		if (Status.State != EMattekarRenditionTransitionState::Preparing)
		{
			return;
		}
		bool bAllTerminal = true;
		bool bAnyFailed = false;
		FString FailureReason;
		for (const FAttemptParticipant& Entry : AttemptParticipants)
		{
			bAllTerminal &= Entry.Terminal != ETerminal::Pending;
			if (Entry.Terminal == ETerminal::Failed)
			{
				bAnyFailed = true;
				if (!FailureReason.IsEmpty())
				{
					FailureReason += TEXT(",");
				}
				FailureReason += Entry.Id.ToString() + TEXT(":") + Entry.Failure.ToString();
			}
		}
		if (!bAllTerminal)
		{
			return;
		}
		if (!bAnyFailed)
		{
			Status.State = EMattekarRenditionTransitionState::ReadyToCommit;
			return;
		}
		const bool bCanFallback = Status.AttemptIndex + 1 <
			FMattekarRenditionP1Limits::MaxFallbackAttempts &&
			NowSeconds < Context.DeadlineSeconds;
		// A failed owner invalidates the candidate selected for every family it owns.
		// Advance the immutable attempt plan to the next admitted lower rendition before
		// retrying; retrying the same advertised-but-unpreparable candidate can never recover.
		uint8 FailedFamilyMask = 0;
		if (bCanFallback)
		{
			for (const FAttemptParticipant& Entry : AttemptParticipants)
			{
				if (Entry.Terminal == ETerminal::Failed)
				{
					FailedFamilyMask |= Entry.FamilyMask;
				}
			}
			for (int32 FamilyIndex = 0; FamilyIndex < MattekarRenditionSubsystemInternal::FamilyCount; ++FamilyIndex)
			{
				if ((FailedFamilyMask & (1u << FamilyIndex)) == 0)
				{
					continue;
				}
				const EMattekarRenditionFamily Family =
					static_cast<EMattekarRenditionFamily>(FamilyIndex);
				const int32 CurrentChoice =
					static_cast<int32>(Context.ProposedEffective.Get(Family));
				for (int32 Choice = CurrentChoice - 1; Choice >= 0; --Choice)
				{
					if ((AvailableMasks[FamilyIndex] & (1u << Choice)) == 0)
					{
						continue;
					}
					const EMattekarRenditionChoiceV1 NextChoice =
						static_cast<EMattekarRenditionChoiceV1>(Choice);
					Context.ProposedEffective.Set(Family, NextChoice);
					if (Status.Families.IsValidIndex(FamilyIndex))
					{
						Status.Families[FamilyIndex].Effective = NextChoice;
						Status.Families[FamilyIndex].FallbackReason =
							TEXT("CandidatePrepareFailedDownwardFallback");
					}
					break;
				}
			}
		}
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("Rendition prepare attempt %d failed: %s"),
			Status.AttemptIndex, *FailureReason);
		BeginAbort(bCanFallback, NowSeconds, FailureReason);
	}

	void EvaluateAbort(double NowSeconds)
	{
		if (Status.State != EMattekarRenditionTransitionState::WaitingForAbort)
		{
			return;
		}
		for (const FAttemptParticipant& Entry : AttemptParticipants)
		{
			if (!Entry.bAbortAcknowledged)
			{
				return;
			}
		}
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			// Acknowledgement transfers no ownership. Release all staged payloads
			// before a replacement, fallback retry, or retained-previous idle state.
			Entry.Handle.Reset();
		}
		if (bReplacementQueued)
		{
			bReplacementQueued = false;
			StartTransaction(QueuedRequest, QueuedCause, QueuedAtSeconds);
			return;
		}
		if (bAbortForFallback)
		{
			++Status.AttemptIndex;
			Context.AttemptIndex = Status.AttemptIndex;
			for (FAttemptParticipant& Entry : AttemptParticipants)
			{
				Entry.PrepareContext.ProposedEffective = Context.ProposedEffective;
			}
			StartAttempt(NowSeconds);
			return;
		}
		if (bPrepareTimedOut && !bTimeoutRetryStarted)
		{
			UE_LOG(LogMattekarRendition, Warning,
				TEXT("Rendition prepare gen=%llu timed out; retrying the same request once"),
				Context.ProposedGeneration);
			StartTransaction(Requested, Status.Cause, NowSeconds, /*bTimeoutRetry=*/true);
			return;
		}
		Status.State = EMattekarRenditionTransitionState::RetainedPreviousGeneration;
		Status.ParticipantCount = Registered.Num();
	}

	void TimeoutPrepare(double NowSeconds)
	{
		bPrepareTimedOut = true;
		FString Pending;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			if (Entry.Terminal == ETerminal::Pending)
			{
				Entry.Terminal = ETerminal::Failed;
				Entry.Failure = TEXT("PrepareTimeout");
				Pending += (Pending.IsEmpty() ? TEXT("") : TEXT(",")) + Entry.Id.ToString();
			}
		}
		UE_LOG(LogMattekarRendition, Warning,
			TEXT("Rendition prepare deadline passed gen=%llu attempt=%d after %.0f ms; pending: %s"),
			Context.ProposedGeneration, Status.AttemptIndex,
			(NowSeconds - Context.DeadlineSeconds +
				FMattekarRenditionP1Limits::PrepareDeadlineSeconds) * 1000.0, *Pending);
		EvaluateTerminals(NowSeconds);
	}

	void CommitReady()
	{
		bDispatchingCommit = true;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			if (!Entry.Handle.IsValid() ||
				!Entry.Participant->RebaseContinuity(Entry.PrepareContext, *Entry.Handle))
			{
				bDispatchingCommit = false;
				UE_LOG(LogMattekarRendition, Warning,
					TEXT("Rendition commit rebase failed: %s"),
					*Entry.Id.ToString());
				const double NowSeconds = FPlatformTime::Seconds();
				const bool bCanReprepare = Status.AttemptIndex + 1 <
					FMattekarRenditionP1Limits::MaxFallbackAttempts &&
					NowSeconds < Context.DeadlineSeconds;
				BeginAbort(bCanReprepare, NowSeconds,
					Entry.Id.ToString() + TEXT(":ContinuityRebaseFailed"));
				return;
			}
		}
		uint64 PreparedBytes = 0;
		for (const FAttemptParticipant& Entry : AttemptParticipants)
		{
			PreparedBytes += Entry.Handle.IsValid() ? Entry.Handle->AccountedBytes : 0;
		}
		UE_LOG(LogMattekarRendition, Display,
			TEXT("Rendition resident prepare: participants=%d bytes=%llu ms=%.3f"),
			AttemptParticipants.Num(), PreparedBytes,
			(FPlatformTime::Seconds() - PrepareStartedSeconds) * 1000.0);
		const uint64 PreviousGeneration = Status.CommittedGeneration;
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			Entry.Participant->Commit(Entry.PrepareContext, *Entry.Handle);
		}
		for (FAttemptParticipant& Entry : AttemptParticipants)
		{
			Entry.Handle.Reset();
		}
		bDispatchingCommit = false;
		Status.CommittedGeneration = Status.RequestedGeneration;
		Status.RetiringGeneration = PreviousGeneration;
		RetiringReleaseFrame = BeginFrameNumber + 1;
		Status.State = EMattekarRenditionTransitionState::Committed;
		Status.FailureReason.Reset();
		if (bReplacementQueued)
		{
			bReplacementQueued = false;
			StartTransaction(QueuedRequest, QueuedCause, QueuedAtSeconds);
		}
		else
		{
			Status.ParticipantCount = Registered.Num();
		}
	}

	void BeginFrame(double NowSeconds, bool bHoldPrepareDeadline)
	{
		++BeginFrameNumber;
		if (Status.RetiringGeneration != 0 && BeginFrameNumber >= RetiringReleaseFrame)
		{
			Status.RetiringGeneration = 0;
		}
		if (Status.State == EMattekarRenditionTransitionState::Preparing && !bHoldPrepareDeadline &&
			NowSeconds >= Context.DeadlineSeconds)
		{
			TimeoutPrepare(NowSeconds);
		}
		if (Status.State == EMattekarRenditionTransitionState::WaitingForAbort &&
			NowSeconds >= AbortDeadlineSeconds)
		{
			// An unacknowledged participant may still use its prepared payload.
			// Retain handles until the blocked coordinator owner is destroyed.
			Status.State = EMattekarRenditionTransitionState::AbortUnresponsive;
			Status.FailureReason = TEXT("AbortAcknowledgementTimeout");
			Status.ParticipantCount = Registered.Num();
			bReplacementQueued = false;
			return;
		}
		if (Status.State == EMattekarRenditionTransitionState::ReadyToCommit)
		{
			CommitReady();
		}
	}
};

FMattekarRenditionCoordinator::FMattekarRenditionCoordinator()
	: Impl(MakeUnique<FImpl>())
{
}

FMattekarRenditionCoordinator::~FMattekarRenditionCoordinator() = default;

bool FMattekarRenditionCoordinator::RegisterParticipant(
	TSharedRef<IMattekarRenditionParticipant> Participant,
	FString& OutError)
{
	OutError.Reset();
	const FName Id = Participant->GetParticipantId();
	const EMattekarRenditionServiceCapability Capabilities =
		Participant->GetServiceCapabilities();
	constexpr uint32 KnownCapabilities = static_cast<uint32>(
		EMattekarRenditionServiceCapability::RuntimeContentCacheV1);
	if (Id.IsNone() || Participant->GetFamilyMask() == 0 ||
		(static_cast<uint32>(Capabilities) & ~KnownCapabilities) != 0)
	{
		OutError = TEXT("participant id and family mask are required");
		return false;
	}
	if (Impl->Registered.Contains(Id))
	{
		OutError = TEXT("participant id is already registered");
		return false;
	}
	if (Impl->Registered.Num() >= FMattekarRenditionP1Limits::MaxParticipants)
	{
		OutError = TEXT("participant limit reached");
		return false;
	}
	Impl->Registered.Add(Id, Participant);
	Impl->RegisteredCapabilities.Add(Id, Capabilities);
	if (!Impl->IsActive())
	{
		Impl->Status.ParticipantCount = Impl->Registered.Num();
		Impl->Status.RuntimeContentCacheParticipantCount = 0;
		for (const auto& Pair : Impl->RegisteredCapabilities)
		{
			if (EnumHasAnyFlags(Pair.Value,
				EMattekarRenditionServiceCapability::RuntimeContentCacheV1))
			{
				++Impl->Status.RuntimeContentCacheParticipantCount;
			}
		}
	}
	return true;
}

bool FMattekarRenditionCoordinator::UnregisterParticipant(
	FName ParticipantId,
	double NowSeconds,
	FString& OutError)
{
	OutError.Reset();
	if (!Impl->Registered.Remove(ParticipantId))
	{
		OutError = TEXT("participant is not registered");
		return false;
	}
	Impl->RegisteredCapabilities.Remove(ParticipantId);
	if (!Impl->IsActive())
	{
		Impl->Status.ParticipantCount = Impl->Registered.Num();
		Impl->Status.RuntimeContentCacheParticipantCount = 0;
		for (const auto& Pair : Impl->RegisteredCapabilities)
		{
			if (EnumHasAnyFlags(Pair.Value,
				EMattekarRenditionServiceCapability::RuntimeContentCacheV1))
			{
				++Impl->Status.RuntimeContentCacheParticipantCount;
			}
		}
	}
	if (Impl->IsActive() &&
		Impl->Status.State != EMattekarRenditionTransitionState::WaitingForAbort)
	{
		if (FImpl::FAttemptParticipant* Entry = Impl->FindAttempt(ParticipantId))
		{
			Entry->Terminal = FImpl::ETerminal::Failed;
			Entry->Failure = TEXT("ParticipantUnregistered");
			const FString Reason =
				ParticipantId.ToString() + TEXT(":ParticipantUnregistered");
			if (Impl->bBuildingSnapshot)
			{
				Entry->SnapshotFailure = TEXT("ParticipantUnregistered");
			}
			else if (Impl->bDispatchingPrepare)
			{
				Impl->bDeferredAbort = true;
				Impl->DeferredAbortReason = Reason;
			}
			else if (Impl->bDispatchingCommit)
			{
				Impl->QueuedRequest = Impl->Requested;
				Impl->QueuedCause =
					Impl->Context.Cause | EMattekarRenditionCause::Residency;
				Impl->QueuedAtSeconds = NowSeconds;
				Impl->bReplacementQueued = true;
			}
			else
			{
				Impl->BeginAbort(false, NowSeconds, Reason);
			}
		}
	}
	return true;
}

void FMattekarRenditionCoordinator::InitializeRequest(
	const FMattekarRenditionRequestVector& Request)
{
	if (!Request.IsValid() || Impl->IsActive())
	{
		return;
	}
	Impl->Requested = Request;
	Impl->SetFamilyStatus(Request);
	Impl->bRequestInitialized = true;
}

void FMattekarRenditionCoordinator::SetEnvironmentPresentationDemand(bool bEnabled)
{
	if (Impl->bEnvironmentPresentationDemand == bEnabled)
	{
		return;
	}
	Impl->bEnvironmentPresentationDemand = bEnabled;
	if (!Impl->IsActive())
	{
		Impl->SetFamilyStatus(Impl->Requested);
	}
}

void FMattekarRenditionCoordinator::SetWaterPresentationDemand(bool bEnabled)
{
	if (Impl->bWaterPresentationDemand == bEnabled)
	{
		return;
	}
	Impl->bWaterPresentationDemand = bEnabled;
	if (!Impl->IsActive())
	{
		Impl->SetFamilyStatus(Impl->Requested);
	}
}

void FMattekarRenditionCoordinator::SetWorldArtPresentationDemand(bool bEnabled)
{
	if (Impl->bWorldArtPresentationDemand == bEnabled)
	{
		return;
	}
	Impl->bWorldArtPresentationDemand = bEnabled;
	if (!Impl->IsActive())
	{
		Impl->SetFamilyStatus(Impl->Requested);
	}
}

void FMattekarRenditionCoordinator::UpdateCatalogStatus(
	const FMattekarRenditionStatusSnapshot& DiscoveryStatus)
{
	const bool bCatalogChanged = !Impl->Status.CatalogSnapshotId.IsEmpty() &&
		Impl->Status.CatalogSnapshotId != DiscoveryStatus.CatalogSnapshotId;
	if (bCatalogChanged)
	{
		++Impl->Status.CatalogEpoch;
	}
	Impl->Status.CatalogSnapshotId = DiscoveryStatus.CatalogSnapshotId;
	Impl->Status.MergedKeyCount = DiscoveryStatus.MergedKeyCount;
	Impl->Status.Packs = DiscoveryStatus.Packs;
	Impl->Status.bRepresentationPolicyLoaded = DiscoveryStatus.bRepresentationPolicyLoaded;
	Impl->Status.RepresentationPolicyScopeCount =
		DiscoveryStatus.RepresentationPolicyScopeCount;
	Impl->Status.RepresentationPolicyExactCount =
		DiscoveryStatus.RepresentationPolicyExactCount;
	Impl->Status.bRendererCapabilityPublished =
		DiscoveryStatus.bRendererCapabilityPublished;
	Impl->Status.RendererFeatureLevel = DiscoveryStatus.RendererFeatureLevel;
	Impl->Status.RendererRequiredCapabilityMask =
		DiscoveryStatus.RendererRequiredCapabilityMask;
	for (int32 Index = 0;
		Index < Impl->Status.Families.Num() && Index < DiscoveryStatus.Families.Num();
		++Index)
	{
		Impl->Status.Families[Index].AvailableMask =
			DiscoveryStatus.Families[Index].AvailableMask;
		Impl->AvailableMasks[Index] = DiscoveryStatus.Families[Index].AvailableMask;
	}
	if (!DiscoveryStatus.FailureReason.IsEmpty())
	{
		if ((Impl->Status.State == EMattekarRenditionTransitionState::OwnerBlocked ||
			Impl->Status.State == EMattekarRenditionTransitionState::AbortUnresponsive) &&
			!Impl->Status.FailureReason.IsEmpty())
		{
			Impl->Status.FailureReason += TEXT("; ");
			Impl->Status.FailureReason += DiscoveryStatus.FailureReason;
		}
		else
		{
			Impl->Status.FailureReason = DiscoveryStatus.FailureReason;
		}
	}
	if (bCatalogChanged && Impl->bRequestInitialized &&
		Impl->Status.State != EMattekarRenditionTransitionState::AbortUnresponsive &&
		Impl->Status.State != EMattekarRenditionTransitionState::OwnerBlocked)
	{
		const double NowSeconds = FPlatformTime::Seconds();
		if (Impl->IsActive())
		{
			Impl->QueuedRequest = Impl->Requested;
			Impl->QueuedCause = Impl->Context.Cause | EMattekarRenditionCause::Catalog;
			Impl->QueuedAtSeconds = NowSeconds;
			Impl->bReplacementQueued = true;
			if (Impl->Status.State !=
				EMattekarRenditionTransitionState::WaitingForAbort)
			{
				if (Impl->bBuildingSnapshot)
				{
					// The replacement starts after the immutable snapshot build returns.
				}
				else if (Impl->bDispatchingPrepare)
				{
					Impl->bDeferredAbort = true;
					Impl->DeferredAbortReason = TEXT("CatalogEpochChanged");
				}
				else if (!Impl->bDispatchingCommit)
				{
					Impl->BeginAbort(false, NowSeconds, TEXT("CatalogEpochChanged"));
				}
			}
		}
		else
		{
			Impl->StartTransaction(
				Impl->Requested, EMattekarRenditionCause::Catalog, NowSeconds);
		}
	}
}

void FMattekarRenditionCoordinator::UpdateRepresentationPlanStatus(
	const FString& PlanHash,
	const FString& RouteId,
	const FString& AttemptedRuntimeRouteId,
	EMattekarRepresentationFallbackReason Reason)
{
	Impl->Status.RepresentationPlanHash = PlanHash;
	Impl->Status.RepresentationRouteId = RouteId;
	Impl->Status.AttemptedRuntimeRouteId = AttemptedRuntimeRouteId;
	Impl->Status.RepresentationPlanReason = static_cast<int32>(Reason);
}

void FMattekarRenditionCoordinator::BlockOwnerAtInitialization(
	const FString& FailureReason)
{
	const FString Reason = FailureReason.IsEmpty()
		? TEXT("RenditionOwnerInitializationFailed") : FailureReason;
	if (!Impl->Status.FailureReason.IsEmpty())
	{
		Impl->Status.FailureReason += TEXT("; ");
	}
	Impl->Status.FailureReason += Reason;
	Impl->Status.State = EMattekarRenditionTransitionState::OwnerBlocked;
	Impl->bReplacementQueued = false;
}

bool FMattekarRenditionCoordinator::RequestTransition(
	const FMattekarRenditionRequestVector& Request,
	EMattekarRenditionCause Cause,
	double NowSeconds,
	FString& OutError)
{
	OutError.Reset();
	if (!Request.IsValid() || Cause == EMattekarRenditionCause::None)
	{
		OutError = TEXT("valid request and non-empty cause are required");
		return false;
	}
	if (Impl->Status.State == EMattekarRenditionTransitionState::AbortUnresponsive ||
		Impl->Status.State == EMattekarRenditionTransitionState::OwnerBlocked)
	{
		OutError = TEXT("rendition owner is blocked until recovery");
		return false;
	}
	if (Impl->IsActive())
	{
		Impl->QueuedRequest = Request;
		Impl->QueuedCause = Cause;
		Impl->QueuedAtSeconds = NowSeconds;
		Impl->bReplacementQueued = true;
		if (Impl->Status.State != EMattekarRenditionTransitionState::WaitingForAbort)
		{
			if (Impl->bBuildingSnapshot)
			{
				// No participant has prepared work yet; replace after snapshot capture.
			}
			else if (Impl->bDispatchingPrepare)
			{
				Impl->bDeferredAbort = true;
				Impl->DeferredAbortReason = TEXT("ReplacedByNewerApply");
			}
			else if (!Impl->bDispatchingCommit)
			{
				Impl->BeginAbort(false, NowSeconds, TEXT("ReplacedByNewerApply"));
			}
		}
		return true;
	}
	Impl->StartTransaction(Request, Cause, NowSeconds);
	return true;
}

void FMattekarRenditionCoordinator::OnBeginFrame(double NowSeconds, bool bHoldPrepareDeadline)
{
	Impl->BeginFrame(NowSeconds, bHoldPrepareDeadline);
}

const FMattekarRenditionStatusSnapshot&
FMattekarRenditionCoordinator::GetStatus() const
{
	return Impl->Status;
}

bool FMattekarRenditionCoordinator::IsTransitionActive() const
{
	return Impl->IsActive();
}

bool FMattekarRenditionCoordinator::ParticipantHasServiceCapability(
	FName ParticipantId, EMattekarRenditionServiceCapability Capability) const
{
	const EMattekarRenditionServiceCapability* Registered =
		Impl->RegisteredCapabilities.Find(ParticipantId);
	return Registered != nullptr && EnumHasAllFlags(*Registered, Capability);
}
