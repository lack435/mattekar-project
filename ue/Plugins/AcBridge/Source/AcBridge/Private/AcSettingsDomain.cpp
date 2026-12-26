#include "AcSettingsDomain.h"

#include "AcBridgeInputWriter.h"
#include "AcBridgeReader.h"
#include "AcBridgeSubsystem.h"
#include "AcCore/AcPlayerStateActions.h"
#include "AcDomainSources.h"
#include "AcFrameContext.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativePlayerState.h"
#include "AcMessageShadowDomain.h"
#include "AcNativePlayerState.h"
#include "AcPlayerOptionCatalog.h"
#include "AcServerFeatures.h"
#include "AcBridgeLog.h"
#include "AcSettingsModel.h"
#include "AcUiModel.h"
#include "AcUiTheme.h"
#include "AcUiThemePickerLayer.h"
#include "Misc/App.h"
#include "MattekarPlayerSettings.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "MattekarSettingsSubsystem.h"
#include "ac_bridge_protocol.h"

void UAcSettingsDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	if (UGameInstance* GameInstance = Owner.GetWorld() ? Owner.GetWorld()->GetGameInstance() : nullptr)
	{
		SettingsSubsystem = GameInstance->GetSubsystem<UMattekarSettingsSubsystem>();
	}
}

void UAcSettingsDomain::Deinitialize()
{
	OnBridgeLost();
	SettingsSubsystem = nullptr;
	Subsystem = nullptr;
}

void UAcSettingsDomain::TickDomain(const FAcFrameContextV2& Ctx, float)
{
	if (SnapshotGeneration != 0u && (!Ctx.bInWorld || Ctx.PlayerGuid != SnapshotPlayerIid ||
		Ctx.BridgeEpoch != SnapshotBridgeEpoch))
	{
		OnBridgeLost();
	}
	if (Subsystem == nullptr || SettingsSubsystem == nullptr ||
		Subsystem->GetReader() == nullptr)
	{
		return;
	}
	ShowThemeHintIfDue(Ctx);
	FAcPlayerOptionState Snapshot;
	bool bSnapshotRejected = false;
	if (Subsystem->GetReader()->ReadPlayerOptions(
		LastSnapshotSeq, Snapshot, &bSnapshotRejected))
	{
		if (Snapshot.bValid && Snapshot.bComplete && Ctx.bInWorld &&
			Ctx.PlayerGuid != 0u && Snapshot.PlayerIid == Ctx.PlayerGuid)
		{
			const bool bNative = Subsystem->GetReader()->IsNative();
			const bool bNativeFinished = bNative && bPlanActive && Snapshot.Generation != SnapshotGeneration &&
				Snapshot.PlayerEpoch == PlanPlayerEpoch && Snapshot.PlayerIid == PlanPlayerIid;
			ApplySnapshot(Snapshot);
			if (bNativeFinished)
			{
				if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
				{
					for (const FPlanEntry& Entry : Plan)
					{
						const FAcPlayerOptionDefinition& Definition = *AcPlayerOptionCatalog::Find(Entry.Id);
						const bool bApplied = AcPlayerOptionCatalog::ToPlayerValue(
							Definition, CurrentNativeValue(Definition.NativeOptionId));
						Model->CommitGameplayOption(Entry.Id, bApplied);
					}
				}
				CompletedOptionCount = Plan.Num();
				FinishPlan(NSLOCTEXT("MattekarSettings", "SettingsSaved", "Settings saved."), true);
			}
		}
		else
		{
			if (bPlanActive)
			{
				StopPlan(NSLOCTEXT("MattekarSettings", "GameplaySnapshotUnavailableReason",
					"the authoritative player snapshot became unavailable"));
			}
			if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
			{
				Model->ClearGameplaySnapshot();
			}
			SnapshotBridgeEpoch = 0u;
			SnapshotPlayerEpoch = 0u;
			SnapshotPlayerIid = 0u;
			SnapshotGeneration = 0u;
			SnapshotSupportedBits = 0u;
			SnapshotValueBits = 0u;
			SnapshotDefaultBits = 0u;
			return;
		}
	}
	else if (bSnapshotRejected)
	{
		if (bPlanActive)
		{
			StopPlan(NSLOCTEXT("MattekarSettings", "GameplaySnapshotRejectedReason",
				"the authoritative player snapshot was rejected"));
		}
		if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
		{
			Model->ClearGameplaySnapshot();
		}
		SnapshotBridgeEpoch = 0u;
		SnapshotPlayerEpoch = 0u;
		SnapshotPlayerIid = 0u;
		SnapshotGeneration = 0u;
		SnapshotSupportedBits = 0u;
		SnapshotValueBits = 0u;
		SnapshotDefaultBits = 0u;
	}
	else if (Ctx.bInWorld && Ctx.PlayerGuid == SnapshotPlayerIid && Ctx.BridgeEpoch == SnapshotBridgeEpoch)
	{
		PublishGameplaySnapshot(false);
	}

	if (Subsystem->GetReader()->IsNative())
	{
		return;
	}
	FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	FAcPlayerOptionResultState Result;
	if (Subsystem->GetReader()->ReadPlayerOptionResult(LastResultSeq, Result))
	{
		LastTerminalState = Result.TerminalState;
		ProcessResult(Result);
		PendingAckSeq = Result.PublishedSeq;
		PendingAckRequestSeq = Result.RequestSeq;
		PendingAckRequestId = Result.RequestId;
		PendingAckTerminalState = Result.TerminalState;
	}
	if (PendingAckSeq != 0u && Writer != nullptr &&
		Writer->AcknowledgePlayerOptionResult(
			PendingAckSeq, PendingAckRequestSeq,
			PendingAckRequestId, PendingAckTerminalState))
	{
		PendingAckSeq = 0u;
		PendingAckRequestSeq = 0u;
		PendingAckRequestId = 0u;
		PendingAckTerminalState = 0u;
	}

	if (bPlanActive && ActiveRequestId != 0u && !bPlanStopping &&
		FPlatformTime::Seconds() >= ActiveDeadlineSeconds)
	{
		bPlanStopping = true;
		if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
		{
			Model->SetStatus(FText::Format(NSLOCTEXT("MattekarSettings",
				"GameplayRequestIndeterminate",
				"Local settings applied. Gameplay options: {0} committed; current request is indeterminate after 15 seconds and will not retry."),
				FText::AsNumber(CompletedOptionCount)));
		}
	}
	if (bPlanActive && ActiveRequestId != 0u && bPlanStopping &&
		FPlatformTime::Seconds() >= TerminalGraceDeadlineSeconds)
	{
		FinishPlan(FText::Format(NSLOCTEXT("MattekarSettings",
			"GameplayRequestNoTerminal",
			"Local settings applied. Gameplay options: {0} committed; the current request produced no terminal after its 15-second deadline and receipt grace, so remaining changes stopped and nothing was retried."),
			FText::AsNumber(CompletedOptionCount)));
		return;
	}
	if (bPlanActive && ActiveRequestId == 0u && !bPlanStopping)
	{
		SubmitNext();
	}
}

void UAcSettingsDomain::OnBridgeLost()
{
	if (SettingsSubsystem != nullptr)
	{
		if (bPlanActive)
		{
			StopPlan(NSLOCTEXT("MattekarSettings", "GameplayIdentityChangedReason",
				"bridge or player identity changed"));
		}
		if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
		{
			Model->ClearGameplaySnapshot();
		}
	}
	LastSnapshotSeq = 0u;
	LastResultSeq = 0u;
	PendingAckSeq = 0u;
	PendingAckRequestSeq = 0u;
	PendingAckRequestId = 0u;
	PendingAckTerminalState = 0u;
	SnapshotBridgeEpoch = 0u;
	SnapshotPlayerEpoch = 0u;
	SnapshotPlayerIid = 0u;
	SnapshotGeneration = 0u;
	SnapshotSupportedBits = 0u;
	SnapshotValueBits = 0u;
	SnapshotDefaultBits = 0u;
}

void UAcSettingsDomain::ApplySnapshot(const FAcPlayerOptionState& Snapshot)
{
	const bool bIdentityChanged = SnapshotBridgeEpoch != 0u &&
		(SnapshotBridgeEpoch != Snapshot.BridgeEpoch ||
		 SnapshotPlayerEpoch != Snapshot.PlayerEpoch ||
		 SnapshotPlayerIid != Snapshot.PlayerIid);
	SnapshotBridgeEpoch = Snapshot.BridgeEpoch;
	SnapshotPlayerEpoch = Snapshot.PlayerEpoch;
	SnapshotPlayerIid = Snapshot.PlayerIid;
	SnapshotGeneration = Snapshot.Generation;
	SnapshotSupportedBits = Snapshot.SupportedBits;
	SnapshotValueBits = Snapshot.ValueBits;
	SnapshotDefaultBits = Snapshot.DefaultBits;
	if (bIdentityChanged && bPlanActive)
	{
		StopPlan(NSLOCTEXT("MattekarSettings", "GameplayIdentityChangedReason",
			"bridge or player identity changed"));
	}
	PublishGameplaySnapshot(true);
}

void UAcSettingsDomain::PublishGameplaySnapshot(bool bSnapshotChanged)
{
	if (!SnapshotGeneration)
	{
		return;
	}
	uint64 ValueBits = SnapshotValueBits;
	uint64 DefaultBits = SnapshotDefaultBits;
	if (AcDomainSources::UsesCore(EAcStoredDomain::Settings))
	{
		const UAcMessageShadowDomain* Shadow = Subsystem->GetDomain<UAcMessageShadowDomain>();
		if (Shadow && Shadow->ReadCorePlayerOptionBits(SnapshotBridgeEpoch, SnapshotPlayerIid, ValueBits))
		{
			ValueBits = AcCore::OverlayLocalPlayerOptionBits(ValueBits, SnapshotValueBits);
			DefaultBits = AcCore::DefaultPlayerOptionBits;
		}
	}
	// An option of a feature this server lacks is not offered.
	const uint64 SupportedBits = SnapshotSupportedBits & ~AcServerFeatures::GetUnsupportedPlayerOptions(Subsystem);
	ValueBits &= SupportedBits;
	DefaultBits &= SupportedBits;
	if (!bSnapshotChanged && SupportedBits == PublishedSupportedBits && ValueBits == PublishedValueBits && DefaultBits == PublishedDefaultBits)
	{
		return;
	}
	if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
	{
		Model->SetGameplaySnapshot(
			SnapshotBridgeEpoch, SnapshotPlayerEpoch, SnapshotPlayerIid,
			SnapshotGeneration, SupportedBits, ValueBits, DefaultBits);
		PublishedValueBits = ValueBits;
		PublishedSupportedBits = SupportedBits;
		PublishedDefaultBits = DefaultBits;
	}
}

bool UAcSettingsDomain::BeginApplyPlan()
{
	UAcSettingsModel* Model = SettingsSubsystem != nullptr
		? SettingsSubsystem->GetSettingsModel() : nullptr;
	if (Model == nullptr || bPlanActive)
	{
		return false;
	}
	const TArray<FName> Changed = Model->GetChangedGameplayOptions();
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		return SubmitNativeOptions(*Lobby, Changed, true);
	}
	if (Changed.IsEmpty())
	{
		return false;
	}
	if (!Model->IsGameplayAvailable() || SnapshotBridgeEpoch == 0u ||
		SnapshotPlayerEpoch == 0u || SnapshotPlayerIid == 0u ||
		SnapshotGeneration == 0u)
	{
		Model->SetStatus(NSLOCTEXT("MattekarSettings", "GameplayApplySnapshotUnavailable",
			"Local settings applied. Gameplay options were not submitted because the authoritative character snapshot is unavailable."));
		return false;
	}
	Plan.Reset();
	for (FName Id : Changed)
	{
		bool bDesired = false;
		if (Model->GetGameplayDraftValue(Id, bDesired) &&
			AcPlayerOptionCatalog::Find(Id) != nullptr)
		{
			FPlanEntry& Entry = Plan.AddDefaulted_GetRef();
			Entry.Id = Id;
			Entry.bDesiredPlayerValue = bDesired;
		}
	}
	if (Plan.IsEmpty())
	{
		return false;
	}
	PlanIndex = 0;
	bPlanActive = true;
	bPlanStopping = false;
	PlanBridgeEpoch = SnapshotBridgeEpoch;
	PlanPlayerEpoch = SnapshotPlayerEpoch;
	PlanPlayerIid = SnapshotPlayerIid;
	ActiveRequestId = 0u;
	ActiveRequestSeq = 0u;
	ActiveOptionId = 0u;
	bActiveDesiredNativeValue = false;
	ActiveDeadlineSeconds = 0.0;
	TerminalGraceDeadlineSeconds = 0.0;
	CompletedOptionCount = 0u;
	if (NextRequestId == 0u)
	{
		NextRequestId = FPlatformTime::Cycles64();
		if (NextRequestId == 0u) { NextRequestId = 1u; }
	}
	Model->SetGameplayApplyPending(true);
	Model->SetStatus(FText::Format(NSLOCTEXT("MattekarSettings", "GameplayApplyStarted",
		"Local settings applied. Applying {0} character gameplay option(s)..."),
		FText::AsNumber(Plan.Num())));
	return true;
}

bool UAcSettingsDomain::RequestGameplayOption(
	FName Id, bool bDesiredPlayerValue)
{
	const TPair<FName, bool> Edit(Id, bDesiredPlayerValue);
	return RequestGameplayOptions(MakeArrayView(&Edit, 1));
}

bool UAcSettingsDomain::RequestGameplayOptions(TConstArrayView<TPair<FName, bool>> Edits)
{
	UAcSettingsModel* Model = SettingsSubsystem != nullptr
		? SettingsSubsystem->GetSettingsModel() : nullptr;
	if (Model == nullptr || Edits.IsEmpty() || bPlanActive || Model->IsGameplayApplyPending() ||
		!Model->IsGameplayAvailable() || SnapshotBridgeEpoch == 0u ||
		SnapshotPlayerEpoch == 0u || SnapshotPlayerIid == 0u ||
		SnapshotGeneration == 0u)
	{
		return false;
	}
	TArray<FName> Ids;
	for (const TPair<FName, bool>& Edit : Edits)
	{
		const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(Edit.Key);
		bool bCurrent = false;
		if (Definition == nullptr ||
			(SnapshotSupportedBits & (uint64{1} << Definition->NativeOptionId)) == 0u ||
			!Model->GetGameplayCommittedValue(Edit.Key, bCurrent))
		{
			return false;
		}
		Ids.Add(Edit.Key);
	}
	for (const TPair<FName, bool>& Edit : Edits)
	{
		Model->SetGameplayDraftValue(Edit.Key, Edit.Value);
	}
	if (UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
		Lobby && Lobby->IsNativeBackend())
	{
		return SubmitNativeOptions(*Lobby, Ids, false);
	}
	Plan.Reset();
	for (const TPair<FName, bool>& Edit : Edits)
	{
		Plan.Add({Edit.Key, Edit.Value});
	}
	PlanIndex = 0;
	bPlanActive = true;
	bPlanStopping = false;
	PlanBridgeEpoch = SnapshotBridgeEpoch;
	PlanPlayerEpoch = SnapshotPlayerEpoch;
	PlanPlayerIid = SnapshotPlayerIid;
	ActiveRequestId = 0u;
	ActiveRequestSeq = 0u;
	ActiveOptionId = 0u;
	bActiveDesiredNativeValue = false;
	ActiveDeadlineSeconds = 0.0;
	TerminalGraceDeadlineSeconds = 0.0;
	CompletedOptionCount = 0u;
	if (NextRequestId == 0u)
	{
		NextRequestId = FPlatformTime::Cycles64();
		if (NextRequestId == 0u) NextRequestId = 1u;
	}
	Model->SetGameplayApplyPending(true);
	Model->SetStatus(NSLOCTEXT("MattekarSettings", "GameplayInlineApplyStarted",
		"Applying character gameplay option..."));
	return true;
}

bool UAcSettingsDomain::RequestNativeGameplayOptions(EAcNativeOptionPreview Preview, TConstArrayView<TPair<FName, bool>> Edits)
{
	UAcSettingsModel* Model = SettingsSubsystem ? SettingsSubsystem->GetSettingsModel() : nullptr;
	UAcLobbyDomain* Lobby = Subsystem ? Subsystem->GetDomain<UAcLobbyDomain>() : nullptr;
	if (!Model || !Lobby || !Lobby->IsNativeBackend() || bPlanActive || !Model->IsGameplayAvailable() ||
		SnapshotPlayerEpoch == 0u || SnapshotPlayerIid == 0u || SnapshotGeneration == 0u ||
		Preview == EAcNativeOptionPreview::None || (Preview == EAcNativeOptionPreview::Update ? Edits.IsEmpty() : !Edits.IsEmpty()))
	{
		return false;
	}
	TArray<FPlanEntry> Entries;
	Entries.Reserve(Edits.Num());
	for (const TPair<FName, bool>& Edit : Edits)
	{
		const FAcPlayerOptionDefinition* Definition = AcPlayerOptionCatalog::Find(Edit.Key);
		bool bCurrent = false;
		if (!Definition || !ReadPlayerOption(Definition->NativeOptionId, bCurrent))
		{
			return false;
		}
		Entries.Add({Edit.Key, Edit.Value});
	}
	return SubmitNativeOptionPlan(*Lobby, *Model, MoveTemp(Entries), Preview == EAcNativeOptionPreview::Apply, Preview);
}

bool UAcSettingsDomain::SubmitNativeOptions(UAcLobbyDomain& Lobby, TConstArrayView<FName> Changed, bool bSave)
{
	UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel();
	if (!Model || !Model->IsGameplayAvailable())
	{
		return false;
	}

	TArray<FPlanEntry> Entries;
	for (FName Id : Changed)
	{
		bool bDesired = false;
		if (AcPlayerOptionCatalog::Find(Id) && Model->GetGameplayDraftValue(Id, bDesired))
		{
			Entries.Add({Id, bDesired});
		}
	}
	return SubmitNativeOptionPlan(Lobby, *Model, MoveTemp(Entries), bSave, EAcNativeOptionPreview::None);
}

bool UAcSettingsDomain::SubmitNativeOptionPlan(UAcLobbyDomain& Lobby, UAcSettingsModel& Model,
	TArray<FPlanEntry> Entries, bool bSave, EAcNativeOptionPreview Preview)
{
	FAcNativeOptionEdits Edits;
	Edits.bSave = bSave;
	Edits.Preview = Preview;
	for (const FPlanEntry& Entry : Entries)
	{
		const FAcPlayerOptionDefinition& Definition = *AcPlayerOptionCatalog::Find(Entry.Id);
		const bool bEnabled = AcPlayerOptionCatalog::ToNativeValue(Definition, Entry.bDesiredPlayerValue);
		Edits.Options.Add({Definition.NativeOptionId, bEnabled ? 1 : 0});
	}
	if (!AcLobbyNativePlayerState::RequestPlayerState(Lobby, {MoveTemp(Edits)}))
	{
		Plan.Reset();
		Model.SetStatus(NSLOCTEXT("MattekarSettings", "NativeOptionsUnavailable",
			"The character session could not take the gameplay options."));
		return false;
	}
	Plan = MoveTemp(Entries);
	bPlanActive = true;
	PlanPlayerEpoch = SnapshotPlayerEpoch;
	PlanPlayerIid = SnapshotPlayerIid;
	Model.SetGameplayApplyPending(true);
	return true;
}

// The snapshot is a 64-bit set; both backends publish indices 0-52 (AC_PLAYER_OPTION_COUNT; 52 is Listen to PK death
// messages) and the rest read zero.
static constexpr uint32 SnapshotBitCount = 64u;

bool UAcSettingsDomain::CurrentNativeValue(uint32 OptionId) const
{
	return OptionId < SnapshotBitCount &&
		(SnapshotValueBits & (uint64{1} << OptionId)) != 0u;
}

bool UAcSettingsDomain::ReadPlayerOption(uint32 OptionId, bool& bOutEnabled) const
{
	if (SnapshotGeneration == 0u || OptionId >= AC_PLAYER_OPTION_COUNT)
	{
		return false;
	}
	bOutEnabled = CurrentNativeValue(OptionId);
	return true;
}

void UAcSettingsDomain::SubmitNext()
{
	UAcSettingsModel* Model = SettingsSubsystem != nullptr
		? SettingsSubsystem->GetSettingsModel() : nullptr;
	if (!bPlanActive || Model == nullptr)
	{
		return;
	}
	if (PlanIndex >= Plan.Num())
	{
		// The committed-option count is proof-harness detail; the log and the mirror
		// status still carry it. The player gets the same confirmation either path.
		FinishPlan(NSLOCTEXT("MattekarSettings", "SettingsSaved", "Settings saved."), true);
		return;
	}
	if (SnapshotBridgeEpoch != PlanBridgeEpoch ||
		SnapshotPlayerEpoch != PlanPlayerEpoch ||
		SnapshotPlayerIid != PlanPlayerIid)
	{
		StopPlan(NSLOCTEXT("MattekarSettings", "GameplayIdentityChangedReason",
			"bridge or player identity changed"));
		return;
	}
	const FPlanEntry& Entry = Plan[PlanIndex];
	const FAcPlayerOptionDefinition* Definition =
		AcPlayerOptionCatalog::Find(Entry.Id);
	if (Definition == nullptr ||
		(SnapshotSupportedBits &
			(uint64{1} << Definition->NativeOptionId)) == 0u)
	{
		StopPlan(NSLOCTEXT("MattekarSettings", "GameplayOptionUnsupportedReason",
			"the option is no longer supported"));
		return;
	}
	const bool bDesiredNative = AcPlayerOptionCatalog::ToNativeValue(
		*Definition, Entry.bDesiredPlayerValue);
	if (CurrentNativeValue(Definition->NativeOptionId) == bDesiredNative)
	{
		Model->CommitGameplayOption(
			Entry.Id, Entry.bDesiredPlayerValue);
		++CompletedOptionCount;
		++PlanIndex;
		return;
	}
	FAcBridgeInputWriter* Writer =
		Subsystem ? Subsystem->GetInputWriter() : nullptr;
	if (Writer == nullptr)
	{
		StopPlan(NSLOCTEXT("MattekarSettings", "GameplayWriterUnavailableReason",
			"the option writer is unavailable"));
		return;
	}
	FAcPlayerOptionRequest Request;
	Request.RequestId = ++NextRequestId;
	if (Request.RequestId == 0u) { Request.RequestId = ++NextRequestId; }
	Request.BridgeEpoch = SnapshotBridgeEpoch;
	Request.PlayerEpoch = SnapshotPlayerEpoch;
	Request.PlayerIid = SnapshotPlayerIid;
	Request.ExpectedGeneration = SnapshotGeneration;
	Request.OptionId = Definition->NativeOptionId;
	Request.bDesiredValue = bDesiredNative;
	uint32 RequestSeq = 0u;
	if (!Writer->SubmitPlayerOption(Request, RequestSeq))
	{
		const double Now = FPlatformTime::Seconds();
		if (ActiveDeadlineSeconds <= 0.0)
		{
			ActiveDeadlineSeconds = Now + 15.0;
		}
		else if (Now >= ActiveDeadlineSeconds)
		{
			StopPlan(NSLOCTEXT("MattekarSettings", "GameplaySubmitTimedOutReason",
				"the option request could not be submitted within 15 seconds"));
		}
		return;
	}
	ActiveRequestId = Request.RequestId;
	ActiveRequestSeq = RequestSeq;
	ActiveOptionId = Request.OptionId;
	bActiveDesiredNativeValue = Request.bDesiredValue;
	ActiveDeadlineSeconds = FPlatformTime::Seconds() + 15.0;
	TerminalGraceDeadlineSeconds = ActiveDeadlineSeconds + 5.0;
}

void UAcSettingsDomain::ProcessResult(
	const FAcPlayerOptionResultState& Result)
{
	if (!bPlanActive || ActiveRequestId == 0u ||
		Result.RequestId != ActiveRequestId ||
		Result.RequestSeq != ActiveRequestSeq ||
		Result.OptionId != ActiveOptionId ||
		Result.bDesiredValue != bActiveDesiredNativeValue)
	{
		return;
	}
	if (Result.SubmittedBridgeEpoch != PlanBridgeEpoch ||
		Result.SubmittedPlayerEpoch != PlanPlayerEpoch ||
		Result.SubmittedPlayerIid != PlanPlayerIid ||
		(Result.TerminalState == AC_PLAYER_OPTION_TERMINAL_SUCCEEDED &&
		 (Result.ObservedBridgeEpoch != PlanBridgeEpoch ||
		  Result.ObservedPlayerEpoch != PlanPlayerEpoch ||
		  Result.ObservedPlayerIid != PlanPlayerIid ||
		  Result.ObservedGeneration == 0u ||
		  Result.bAfterValue != bActiveDesiredNativeValue)))
	{
		StopPlan(NSLOCTEXT("MattekarSettings", "GameplayTerminalMismatchReason",
			"the terminal result identity or postcondition did not match"));
		return;
	}
	ActiveRequestId = 0u;
	ActiveRequestSeq = 0u;
	ActiveOptionId = 0u;
	bActiveDesiredNativeValue = false;
	ActiveDeadlineSeconds = 0.0;
	TerminalGraceDeadlineSeconds = 0.0;
	const bool bSucceeded =
		Result.TerminalState == AC_PLAYER_OPTION_TERMINAL_SUCCEEDED &&
		(Result.Flags & AC_PLAYER_OPTION_RESULT_RECONCILED) != 0u &&
		PlanIndex < Plan.Num();
	if (bSucceeded)
	{
		if (UAcSettingsModel* Model = SettingsSubsystem->GetSettingsModel())
		{
			Model->CommitGameplayOption(
				Plan[PlanIndex].Id,
				Plan[PlanIndex].bDesiredPlayerValue);
		}
		++CompletedOptionCount;
		++PlanIndex;
	}
	if (bPlanStopping)
	{
		FinishPlan(FText::Format(bSucceeded
			? NSLOCTEXT("MattekarSettings", "GameplayDeadlineStoppedRemaining",
				"Local settings applied. Gameplay options: {0} committed; the deadline stopped remaining changes and nothing was retried.")
			: NSLOCTEXT("MattekarSettings", "GameplayRequestEndedAfterDeadline",
				"Local settings applied. Gameplay options: {0} committed; one request ended after the deadline and was not retried."),
			FText::AsNumber(CompletedOptionCount)));
		return;
	}
	if (bSucceeded)
	{
		return;
	}
	StopPlan(FText::Format(NSLOCTEXT("MattekarSettings", "GameplayTerminalFailureReason",
		"option {0} returned terminal state {1} (error {2})"),
		FText::AsNumber(Result.OptionId), FText::AsNumber(Result.TerminalState),
		FText::AsNumber(Result.ErrorCode)));
}

void UAcSettingsDomain::FinishPlan(const FText& Status, bool bTransient)
{
	bPlanActive = false;
	bPlanStopping = false;
	Plan.Reset();
	PlanIndex = 0;
	ActiveRequestId = 0u;
	ActiveRequestSeq = 0u;
	ActiveOptionId = 0u;
	bActiveDesiredNativeValue = false;
	ActiveDeadlineSeconds = 0.0;
	TerminalGraceDeadlineSeconds = 0.0;
	if (UAcSettingsModel* Model = SettingsSubsystem != nullptr
		? SettingsSubsystem->GetSettingsModel() : nullptr)
	{
		Model->SetGameplayApplyPending(false);
		Model->SetStatus(Status, bTransient);
	}
}

void UAcSettingsDomain::StopPlan(const FText& Reason)
{
	FinishPlan(FText::Format(NSLOCTEXT("MattekarSettings", "GameplayApplyStopped",
		"Local settings applied. Gameplay options: {0} committed; remaining changes stopped because {1}. Nothing was retried."),
		FText::AsNumber(CompletedOptionCount), Reason));
}

void UAcSettingsDomain::ShowThemeHintIfDue(const FAcFrameContextV2& Ctx)
{
	UMattekarPlayerSettings* PlayerSettings = UMattekarPlayerSettings::Get();
	AcUiThemePicker::FHintGate Gate;
	Gate.bInWorld = Ctx.bInWorld && Ctx.PlayerGuid != 0u;
	Gate.bShown = PlayerSettings->IsUiStyleHintShown();
	Gate.bDefaultTheme = PlayerSettings->GetUiStyle() == EAcUiStyle::Mattekar;
	Gate.bSettingsIdle = SettingsSubsystem->IsDraftSettled();
	// As the first-run prompts: the editor's settings are the developer's, and automation runs unattended.
	Gate.bAutoOpenAllowed = !GIsEditor && !FApp::IsUnattended();
	UAcUiModel* UiModel = Subsystem->GetUiModel();
	if (!UiModel || !AcUiThemePicker::ShouldShowHint(Gate))
	{
		return;
	}
	UiModel->ShowLocalNotice(NSLOCTEXT("MattekarTheme", "WorldHint",
		"Tip: Settings > Interface > Choose Theme changes how your windows look, with more color or closer to Asheron's Call.")
		.ToString());
	PlayerSettings->SetUiStyleHintShown(true);
	FString Error;
	if (!PlayerSettings->SaveValidated(Error))
	{
		UE_LOG(LogAcUi, Log, TEXT("Theme hint: its flag was not saved (%s); it shows again next session"), *Error);
	}
}
