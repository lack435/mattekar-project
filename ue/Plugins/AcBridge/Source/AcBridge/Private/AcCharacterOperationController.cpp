#include "AcCharacterOperationController.h"
#include "AcRetailCharacterPages.h"
#include "AcCharacterOperationCopy.h"

#include "AcCharacterDomain.h"
#include "AcCharacterModel.h"
#include "AcCharacterOperationPresentationPolicy.h"
#include "AcUiNumberFormat.h"
#include "AcCharacterSheet.h"
#include "AcBridgeSubsystem.h"
#include "AcBridgeReader.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeHarnessSection.h"
#include "AcLobbyDomain.h"
#include "AcLobbyNativeProgression.h"
#include "AcNativeCharacterData.h"
#include "AcNativeSessionTypes.h"
#include "AcNotificationsDomain.h"

#include "HAL/PlatformTime.h"

static const double GAcTrainProposalTimeoutSeconds = 30.0;

// The words the footer shows (ADR 0046 section 9): what happened, in the game's terms.
static const TCHAR* const GAcCharacterChangedText = TEXT("Your character changed, so nothing was trained. Try again.");
static const TCHAR* const GAcRaisingPausedText = TEXT("Raising is paused until the game confirms what happened.");
static const TCHAR* const GAcGameNotConnectedText = TEXT("The game isn't connected.");
static const TCHAR* const GAcGameBusyText = TEXT("The game is busy. Try again.");
static const TCHAR* const GAcCannotRaiseText = TEXT("This can't be raised right now.");

FString AcCharacterOperationErrorText(uint32 ErrorCode, uint32 Operation)
{
	const bool bTrain = Operation == AC_CHARACTER_OPERATION_TRAIN_SKILL;
	switch (ErrorCode)
	{
	case AC_CHARACTER_ERROR_STALE_BRIDGE_EPOCH:
	case AC_CHARACTER_ERROR_STALE_PLAYER_EPOCH:
	case AC_CHARACTER_ERROR_STALE_GENERATION:
	case AC_CHARACTER_ERROR_STALE_VALUE:
	case AC_CHARACTER_ERROR_STALE_CLASS:
		return bTrain ? GAcCharacterChangedText : TEXT("Your character changed, so nothing was raised. Try again.");
	case AC_CHARACTER_ERROR_INVALID_TARGET:
	case AC_CHARACTER_ERROR_INVALID_OPERATION:
		return TEXT("The game didn't accept that request.");
	case AC_CHARACTER_ERROR_SNAPSHOT_UNAVAILABLE:
		return TEXT("Waiting for the game.");
	case AC_CHARACTER_ERROR_NOT_AFFORDABLE:
		return bTrain ? TEXT("You don't have enough skill credits.") : TEXT("You don't have enough XP.");
	case AC_CHARACTER_ERROR_CAPPED:
		return bTrain ? TEXT("This skill can't be trained.") : TEXT("This is at its maximum.");
	case AC_CHARACTER_ERROR_NATIVE_NOT_READY:
		return TEXT("The game can't do that right now.");
	case AC_CHARACTER_ERROR_NATIVE_REJECTED:
	case AC_CHARACTER_ERROR_SERVER_REJECTED:
		return TEXT("The game refused.");
	case AC_CHARACTER_ERROR_NATIVE_EXCEPTION:
		return TEXT("Something went wrong in the game.");
	case AC_CHARACTER_ERROR_TIMEOUT:
		return TEXT("The game didn't answer in time.");
	case AC_CHARACTER_ERROR_BRIDGE_RESET:
		return TEXT("The game disconnected before it answered.");
	case AC_CHARACTER_ERROR_RESULT_BACKPRESSURE:
		return GAcGameBusyText;
	default:
		return TEXT("That didn't work.");
	}
}

void UAcCharacterOperationController::Initialize(UAcCharacterDomain& InOwner)
{
	Owner = &InOwner;
	Reset();
}

void UAcCharacterOperationController::Reset()
{
	LastCharacterResultSeq = 0;
	PendingResultAckSeq = 0;
	PendingResultRequestSeq = 0;
	PendingResultRequestId = 0;
	PendingResultTerminalState = 0;
	bHasDiagnosticOperationResult = false;
	DiagnosticOperation = 0;
	DiagnosticTerminalState = 0;
	DiagnosticAfterValue = 0;
	PendingOperation = FAcCharacterPendingOperation{};
	QuarantinedOperation = FAcCharacterPendingOperation{};
	TrainProposal = FAcCharacterTrainProposal{};
	DeferredNotice.Reset();
}

bool UAcCharacterOperationController::HasOperationConnection() const
{
	UAcBridgeSubsystem* Subsystem = Owner->Subsystem;
	if (!Subsystem || !AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		return false;
	}
	const FAcBridgeReader* Reader = Subsystem->GetReader();
	if (Reader && Reader->IsNative())
	{
		const UAcLobbyDomain* Lobby = Subsystem->GetDomain<UAcLobbyDomain>();
		const FAcNativeSessionUpdate* Update = Lobby ? Lobby->GetNativeUpdate() : nullptr;
		return Update && Update->Phase == EAcNativeSessionPhase::InWorld;
	}
	const FAcBridgeInputWriter* Writer = Subsystem->GetInputWriter();
	return Writer && Writer->IsConnected();
}

bool UAcCharacterOperationController::SubmitOperation(const FAcCharacterOperationRequest& Request, uint64 Cost,
	uint32& OutSequence)
{
	UAcBridgeSubsystem& Subsystem = *Owner->Subsystem;
	const FAcBridgeReader* Reader = Subsystem.GetReader();
	if (Reader && Reader->IsNative())
	{
		UAcLobbyDomain* Lobby = Subsystem.GetDomain<UAcLobbyDomain>();
		return Lobby && Request.BridgeEpoch == Request.PlayerEpoch && Request.ExpectedGeneration <= MAX_uint32 &&
			Cost <= MAX_uint32 && AcLobbyNativeProgression::RequestCharacterAdvance(*Lobby,
				{Request.RequestId, Request.PlayerEpoch, Request.PlayerIid, static_cast<uint32>(Request.ExpectedGeneration),
					Request.Operation, Request.TargetId, static_cast<uint32>(Cost)}, OutSequence);
	}
	FAcBridgeInputWriter* Writer = Subsystem.GetInputWriter();
	return Writer && Writer->SubmitCharacterOperation(Request, OutSequence);
}

bool UAcCharacterOperationController::CanRequestRaise(
	EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10,
	FString& OutReason) const
{
	UAcCharacterModel* Model = Owner->Model;
	OutReason.Reset();
	if (Model == nullptr || !Model->bValid || !Model->bComplete)
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	if (PendingOperation.bActive)
	{
		OutReason = TEXT("Wait for the last raise to finish.");
		return false;
	}
	if (QuarantinedOperation.bActive ||
		Model->bAdvancementQuarantined)
	{
		OutReason = GAcRaisingPausedText;
		return false;
	}
	if (!HasOperationConnection())
	{
		OutReason = GAcGameNotConnectedText;
		return false;
	}
	if (TargetId <= 0)
	{
		OutReason = TEXT("Select an attribute, vital or skill.");
		return false;
	}

	int64 Flags = 0;
	int64 Cost = 0;
	EAcCharacterAdvancementClass AdvancementClass =
		EAcCharacterAdvancementClass::Unavailable;
	if (Target == EAcCharacterAdvancementTarget::Primary ||
		Target == EAcCharacterAdvancementTarget::Vital)
	{
		FAcCharacterStatValue Value;
		const bool bFound =
			Target == EAcCharacterAdvancementTarget::Primary
				? Model->FindPrimary(TargetId, Value)
				: Model->FindVital(TargetId, Value);
		if (!bFound)
		{
			OutReason = GAcCannotRaiseText;
			return false;
		}
		Flags = Value.Flags;
		Cost = bRaise10 ? Value.CostToRaise10 : Value.CostToRaise1;
	}
	else if (Target == EAcCharacterAdvancementTarget::Skill)
	{
		FAcCharacterSkillValue Value;
		if (!Model->FindSkill(TargetId, Value))
		{
			OutReason = GAcCannotRaiseText;
			return false;
		}
		Flags = Value.Flags;
		Cost = bRaise10 ? Value.CostToRaise10 : Value.CostToRaise1;
		AdvancementClass = Value.AdvancementClass;
		if (AdvancementClass != EAcCharacterAdvancementClass::Trained &&
			AdvancementClass != EAcCharacterAdvancementClass::Specialized)
		{
			OutReason = TEXT("Train this skill before spending XP.");
			return false;
		}
	}
	else
	{
		OutReason = TEXT("Select an attribute, vital or skill.");
		return false;
	}

	if ((Flags & AC_CHARACTER_RECORD_VALID) == 0 ||
		(Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0)
	{
		OutReason = GAcCannotRaiseText;
		return false;
	}
	if ((Flags & AC_CHARACTER_RECORD_CAPPED) != 0 || Cost <= 0)
	{
		OutReason = TEXT("This is at its maximum.");
		return false;
	}
	if (Model->AvailableXp < Cost)
	{
		OutReason = FText::Format(NSLOCTEXT("MattekarCharacter", "NeedsXp", "Needs {0} XP; you have {1}."),
			FText::FromString(AcUiNumberFormat::Exact(Cost)),
			FText::FromString(AcUiNumberFormat::Exact(Model->AvailableXp))).ToString();
		return false;
	}
	const int64 RequiredFlag = bRaise10
		? AC_CHARACTER_RECORD_CAN_RAISE_10
		: AC_CHARACTER_RECORD_CAN_RAISE_1;
	if ((Flags & RequiredFlag) == 0)
	{
		OutReason = GAcCannotRaiseText;
		return false;
	}
	return true;
}

bool UAcCharacterOperationController::RequestRaise(
	EAcCharacterAdvancementTarget Target, int32 TargetId, bool bRaise10)
{
	UAcCharacterModel* Model = Owner->Model;
	FString Reason;
	if (!CanRequestRaise(Target, TargetId, bRaise10, Reason) ||
		Owner->Subsystem == nullptr || Model == nullptr)
	{
		if (Model != nullptr && !Reason.IsEmpty())
		{
			SetOperationState(
				EAcCharacterOperationStatus::Unavailable, Reason, false);
		}
		return false;
	}
	FAcCharacterOperationRequest Request;
	const FGuid Guid = FGuid::NewGuid();
	Request.RequestId =
		(static_cast<uint64>(Guid.A ^ Guid.C) << 32) |
		static_cast<uint64>(Guid.B ^ Guid.D);
	if (Request.RequestId == 0u)
	{
		Request.RequestId = 1u;
	}
	Request.BridgeEpoch = Model->BridgeEpoch;
	Request.PlayerEpoch = Model->PlayerEpoch;
	Request.ExpectedGeneration = static_cast<uint64>(Model->Generation);
	Request.PlayerIid = Model->PlayerIid;
	Request.TargetId = static_cast<uint32>(TargetId);

	uint32 BeforeValue = 0u;
	uint64 ExactCost = 0u;
	uint64 BeforeInvestedXp = 0u;
	if (Target == EAcCharacterAdvancementTarget::Primary ||
		Target == EAcCharacterAdvancementTarget::Vital)
	{
		FAcCharacterStatValue Value;
		const bool bFound =
			Target == EAcCharacterAdvancementTarget::Primary
				? Model->FindPrimary(TargetId, Value)
				: Model->FindVital(TargetId, Value);
		if (!bFound) return false;
		Request.Operation =
			Target == EAcCharacterAdvancementTarget::Primary
				? (bRaise10
					? AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_10
					: AC_CHARACTER_OPERATION_RAISE_ATTRIBUTE_1)
				: (bRaise10
					? AC_CHARACTER_OPERATION_RAISE_VITAL_10
					: AC_CHARACTER_OPERATION_RAISE_VITAL_1);
		Request.ExpectedBaseValue = static_cast<uint32>(Value.BaseValue);
		Request.ExpectedEffectiveValue =
			static_cast<uint32>(Value.EffectiveValue);
		BeforeValue = Request.ExpectedBaseValue;
		BeforeInvestedXp = static_cast<uint64>(Value.InvestedXp);
		ExactCost = static_cast<uint64>(
			bRaise10 ? Value.CostToRaise10 : Value.CostToRaise1);
	}
	else
	{
		FAcCharacterSkillValue Value;
		if (!Model->FindSkill(TargetId, Value)) return false;
		Request.Operation = bRaise10
			? AC_CHARACTER_OPERATION_RAISE_SKILL_10
			: AC_CHARACTER_OPERATION_RAISE_SKILL_1;
		Request.ExpectedAdvancementClass =
			static_cast<uint32>(Value.AdvancementClass);
		Request.ExpectedBaseValue = static_cast<uint32>(Value.BaseValue);
		Request.ExpectedEffectiveValue =
			static_cast<uint32>(Value.EffectiveValue);
		BeforeValue = Request.ExpectedBaseValue;
		BeforeInvestedXp = static_cast<uint64>(Value.InvestedXp);
		ExactCost = static_cast<uint64>(
			bRaise10 ? Value.CostToRaise10 : Value.CostToRaise1);
	}

	uint32 RequestSeq = 0u;
	if (!SubmitOperation(Request, ExactCost, RequestSeq) ||
		RequestSeq == 0u)
	{
		SetOperationState(
			EAcCharacterOperationStatus::Unavailable, GAcGameBusyText, false);
		return false;
	}

	FAcCharacterPendingOperation Operation;
	Operation.bActive = true;
	Operation.RequestId = Request.RequestId;
	Operation.RequestSeq = RequestSeq;
	Operation.BridgeEpoch = Request.BridgeEpoch;
	Operation.PlayerEpoch = Request.PlayerEpoch;
	Operation.PlayerIid = Request.PlayerIid;
	Operation.SubmittedGeneration = Request.ExpectedGeneration;
	Operation.Operation = Request.Operation;
	Operation.Target = Target;
	Operation.TargetId = Request.TargetId;
	Operation.BeforeValue = BeforeValue;
	Operation.AdvancementClass = Request.ExpectedAdvancementClass;
	Operation.MaximumRaise = bRaise10 ? 10u : 1u;
	Operation.ExactCost = ExactCost;
	Operation.BeforeInvestedXp = BeforeInvestedXp;
	Operation.BeforeAvailableXp = static_cast<uint64>(Model->AvailableXp);
	Operation.BeforeAvailableSkillCredits = static_cast<uint32>(Model->AvailableSkillCredits);
	BeginPendingOperation(Operation);
	return true;
}

void UAcCharacterOperationController::BeginPendingOperation(const FAcCharacterPendingOperation& Operation)
{
	PendingOperation = Operation;
	// #2533: a request in flight says nothing. A line for it ("Raising Strength...") grew the sheet's footer
	// until the game answered, moving everything above it; the raise and train buttons are off meanwhile,
	// their tooltips saying why ("Wait for the last raise to finish.").
	SetOperationState(EAcCharacterOperationStatus::Pending, FString(), false);
}

void UAcCharacterOperationController::SetOperationState(
	EAcCharacterOperationStatus Status, const FString& Message, bool bQuarantined)
{
	UAcCharacterModel* Model = Owner->Model;
	if (!Model)
	{
		return;
	}
	Model->SetOperationState(Status, Message, bQuarantined);
	// #2533: what came of a raise or a train (a refusal, a cancelled request, a paused raise) is said
	// centre-screen, never as a footer line, so an answer never moves the sheet. Success says nothing.
	// Out of world the centre-screen lines are cleared every frame, so the newest is said at the end of a
	// tick that shows the world, by that tick's own world state (TickNotices; #2559: an answer read on the
	// first frame out of world once posted at once by the last frame's state, and was cleared unseen). A
	// later state replaces it, so a line that no longer holds never shows.
	DeferredNotice.Reset();
	if (!Message.IsEmpty() && Status != EAcCharacterOperationStatus::Pending)
	{
		DeferredNotice = Message;
	}
}

void UAcCharacterOperationController::TickNotices(bool bInWorldNow)
{
	if (bInWorldNow && !DeferredNotice.IsEmpty() && Owner->Notifications)
	{
		Owner->Notifications->Post(FText::FromString(DeferredNotice), EAcNotificationSeverity::Warning);
		DeferredNotice.Reset();
	}
}

bool UAcCharacterOperationController::CanRequestTrain(
	int32 SkillId, FString& OutReason) const
{
	UAcCharacterModel* Model = Owner->Model;
	OutReason.Reset();
	if (Model == nullptr || !Model->bValid || !Model->bComplete)
	{
		OutReason = TEXT("Waiting for the game.");
		return false;
	}
	if (PendingOperation.bActive)
	{
		OutReason = TEXT("Wait for the last raise to finish.");
		return false;
	}
	if (QuarantinedOperation.bActive ||
		Model->bAdvancementQuarantined)
	{
		OutReason = GAcRaisingPausedText;
		return false;
	}
	if (TrainProposal.bActive)
	{
		OutReason = TEXT("Answer the training question first.");
		return false;
	}
	// The gallery can ask from its synthetic snapshot without opening an input writer (#2204).
	// Only the proposal is allowed; ConfirmTrainProposal refuses while the override is armed.
	if (!HasOperationConnection() && AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		OutReason = GAcGameNotConnectedText;
		return false;
	}
	FAcCharacterSkillValue Skill;
	if (SkillId <= 0 || !Model->FindSkill(SkillId, Skill))
	{
		OutReason = TEXT("Select a skill.");
		return false;
	}
	if ((Skill.Flags & AC_CHARACTER_RECORD_VALID) == 0 ||
		(Skill.Flags & AC_CHARACTER_RECORD_UNAVAILABLE) != 0)
	{
		OutReason = TEXT("This skill can't be trained.");
		return false;
	}
	if (Skill.AdvancementClass !=
		EAcCharacterAdvancementClass::Untrained)
	{
		OutReason = TEXT("This skill is already trained.");
		return false;
	}
	if (Skill.TrainCreditCost < 0)
	{
		OutReason = TEXT("The game didn't say what training this skill costs.");
		return false;
	}
	if (Model->AvailableSkillCredits < Skill.TrainCreditCost)
	{
		OutReason = FText::Format(NSLOCTEXT("MattekarCharacter", "NeedsCredits",
			"Needs {0} {0}|plural(one=skill credit,other=skill credits); you have {1}."),
			FText::AsNumber(Skill.TrainCreditCost), FText::AsNumber(Model->AvailableSkillCredits)).ToString();
		return false;
	}
	if ((Skill.Flags & AC_CHARACTER_RECORD_TRAINABLE) == 0)
	{
		OutReason = TEXT("This skill can't be trained right now.");
		return false;
	}
	return true;
}

bool UAcCharacterOperationController::RequestTrain(int32 SkillId)
{
	UAcCharacterModel* Model = Owner->Model;
	if (TrainProposal.bActive)
	{
		// Replaced by the new question, silently.
		CancelTrainProposal(FString(), false);
	}
	FString Reason;
	if (!CanRequestTrain(SkillId, Reason) || Model == nullptr)
	{
		if (Model != nullptr && !Reason.IsEmpty())
		{
			SetOperationState(
				EAcCharacterOperationStatus::Unavailable, Reason, false);
		}
		return false;
	}

	FAcCharacterSkillValue Skill;
	if (!Model->FindSkill(SkillId, Skill))
	{
		return false;
	}
	TrainProposal = FAcCharacterTrainProposal{};
	TrainProposal.bActive = true;
	TrainProposal.BridgeEpoch = Model->BridgeEpoch;
	TrainProposal.PlayerEpoch = Model->PlayerEpoch;
	TrainProposal.PlayerIid = Model->PlayerIid;
	TrainProposal.Generation = static_cast<uint64>(Model->Generation);
	TrainProposal.SkillId = static_cast<uint32>(SkillId);
	TrainProposal.ExpectedBaseValue =
		static_cast<uint32>(Skill.BaseValue);
	TrainProposal.ExpectedEffectiveValue =
		static_cast<uint32>(Skill.EffectiveValue);
	TrainProposal.ExpectedAdvancementClass =
		static_cast<uint32>(Skill.AdvancementClass);
	TrainProposal.ExactCreditCost =
		static_cast<uint32>(Skill.TrainCreditCost);
	TrainProposal.AvailableSkillCredits =
		static_cast<uint32>(Model->AvailableSkillCredits);
	TrainProposal.ExpiresAtSeconds =
		FPlatformTime::Seconds() + GAcTrainProposalTimeoutSeconds;
	TrainProposal.SkillName = Skill.Name;
	if (Owner->RetailPages && Owner->RetailPages->IsHosting())
	{
		if (!Owner->RetailPages->ShowTrainConfirmation(Skill.Name, Skill.TrainCreditCost,
			Model->AvailableSkillCredits - Skill.TrainCreditCost))
		{
			CancelTrainProposal(TEXT("The character sheet isn't available."));
			return false;
		}
		SetOperationState(EAcCharacterOperationStatus::AwaitingConfirmation, FString(), false);
		return true;
	}

	Owner->EnsureCharacterSheet();
	Owner->SetCharacterSheetVisible(true);
	if (Owner->CharacterSheetWidget == nullptr)
	{
		CancelTrainProposal(TEXT("The character sheet isn't available."));
		return false;
	}
	// The question itself is the sheet's prompt; the footer adds nothing while it asks.
	SetOperationState(
		EAcCharacterOperationStatus::AwaitingConfirmation, FString(), false);
	Owner->CharacterSheetWidget->ShowTrainConfirmation(
		Skill.Name, Skill.TrainCreditCost,
		Model->AvailableSkillCredits - Skill.TrainCreditCost);
	if (!Owner->CharacterSheetWidget->IsTrainPromptPending())
	{
		// A sheet that could not ask (never built or presented) must not leave a proposal behind.
		CancelTrainProposal(TEXT("The character sheet isn't available."));
		return false;
	}
	return true;
}

bool UAcCharacterOperationController::IsTrainProposalCurrent(
	FString& OutReason) const
{
	UAcCharacterModel* Model = Owner->Model;
	OutReason.Reset();
	if (!TrainProposal.bActive || Model == nullptr ||
		!Model->bValid || !Model->bComplete)
	{
		OutReason = GAcCharacterChangedText;
		return false;
	}
	if (FPlatformTime::Seconds() >= TrainProposal.ExpiresAtSeconds)
	{
		OutReason = TEXT("The question timed out, so nothing was trained.");
		return false;
	}
	if (Model->BridgeEpoch != TrainProposal.BridgeEpoch ||
		Model->PlayerEpoch != TrainProposal.PlayerEpoch ||
		Model->PlayerIid != TrainProposal.PlayerIid ||
		static_cast<uint64>(Model->Generation) !=
			TrainProposal.Generation)
	{
		OutReason = GAcCharacterChangedText;
		return false;
	}
	FAcCharacterSkillValue Skill;
	if (!Model->FindSkill(
			static_cast<int32>(TrainProposal.SkillId), Skill) ||
		Skill.TrainCreditCost < 0 ||
		Model->AvailableSkillCredits < 0 ||
		!AcCharacterTrainProposalCurrent(
			{
				TrainProposal.bActive,
				FPlatformTime::Seconds(),
				TrainProposal.ExpiresAtSeconds,
				TrainProposal.BridgeEpoch,
				Model->BridgeEpoch,
				TrainProposal.PlayerEpoch,
				Model->PlayerEpoch,
				TrainProposal.PlayerIid,
				Model->PlayerIid,
				TrainProposal.Generation,
				static_cast<uint64>(Model->Generation),
				TrainProposal.SkillId,
				static_cast<uint32>(Skill.Id),
				TrainProposal.ExpectedBaseValue,
				static_cast<uint32>(Skill.BaseValue),
				TrainProposal.ExpectedEffectiveValue,
				static_cast<uint32>(Skill.EffectiveValue),
				TrainProposal.ExpectedAdvancementClass,
				static_cast<uint32>(Skill.AdvancementClass),
				TrainProposal.ExactCreditCost,
				static_cast<uint32>(Skill.TrainCreditCost),
				TrainProposal.AvailableSkillCredits,
				static_cast<uint32>(
					Model->AvailableSkillCredits),
				static_cast<uint32>(Skill.Flags)
			}))
	{
		OutReason = GAcCharacterChangedText;
		return false;
	}
	return true;
}

bool UAcCharacterOperationController::ConfirmTrainProposal()
{
	if (!AcBridgeHarnessSection::GetOverride().IsEmpty())
	{
		CancelTrainProposal(GAcGameNotConnectedText);
		return false;
	}
	UAcCharacterModel* Model = Owner->Model;
	FString Reason;
	if (!IsTrainProposalCurrent(Reason) ||
		Owner->Subsystem == nullptr || Model == nullptr)
	{
		CancelTrainProposal(Reason.IsEmpty() ? FString(GAcCharacterChangedText) : Reason);
		return false;
	}
	if (!HasOperationConnection())
	{
		CancelTrainProposal(GAcGameNotConnectedText);
		return false;
	}

	const FAcCharacterTrainProposal Proposal = TrainProposal;
	FAcCharacterOperationRequest Request;
	const FGuid Guid = FGuid::NewGuid();
	Request.RequestId =
		(static_cast<uint64>(Guid.A ^ Guid.C) << 32) |
		static_cast<uint64>(Guid.B ^ Guid.D);
	if (Request.RequestId == 0u)
	{
		Request.RequestId = 1u;
	}
	Request.BridgeEpoch = Proposal.BridgeEpoch;
	Request.PlayerEpoch = Proposal.PlayerEpoch;
	Request.ExpectedGeneration = Proposal.Generation;
	Request.PlayerIid = Proposal.PlayerIid;
	Request.Operation = AC_CHARACTER_OPERATION_TRAIN_SKILL;
	Request.TargetId = Proposal.SkillId;
	Request.ExpectedAdvancementClass =
		Proposal.ExpectedAdvancementClass;
	Request.ExpectedBaseValue = Proposal.ExpectedBaseValue;
	Request.ExpectedEffectiveValue =
		Proposal.ExpectedEffectiveValue;

	uint32 RequestSeq = 0u;
	if (!SubmitOperation(Request, Proposal.ExactCreditCost, RequestSeq) ||
		RequestSeq == 0u)
	{
		CancelTrainProposal(FString(), false);
		SetOperationState(
			EAcCharacterOperationStatus::Unavailable, GAcGameBusyText, false);
		return false;
	}

	CancelTrainProposal(FString(), false);
	FAcCharacterPendingOperation Operation;
	Operation.bActive = true;
	Operation.RequestId = Request.RequestId;
	Operation.RequestSeq = RequestSeq;
	Operation.BridgeEpoch = Request.BridgeEpoch;
	Operation.PlayerEpoch = Request.PlayerEpoch;
	Operation.PlayerIid = Request.PlayerIid;
	Operation.SubmittedGeneration = Request.ExpectedGeneration;
	Operation.Operation = Request.Operation;
	Operation.Target = EAcCharacterAdvancementTarget::Skill;
	Operation.TargetId = Request.TargetId;
	Operation.BeforeValue = Request.ExpectedBaseValue;
	Operation.AdvancementClass = Request.ExpectedAdvancementClass;
	Operation.MaximumRaise = 0u;
	Operation.ExactCost = Proposal.ExactCreditCost;
	FAcCharacterSkillValue Skill;
	if (Model->FindSkill(static_cast<int32>(Request.TargetId), Skill))
	{
		Operation.BeforeInvestedXp = static_cast<uint64>(Skill.InvestedXp);
	}
	Operation.BeforeAvailableXp = static_cast<uint64>(Model->AvailableXp);
	Operation.BeforeAvailableSkillCredits = Proposal.AvailableSkillCredits;
	BeginPendingOperation(Operation);
	return true;
}

void UAcCharacterOperationController::CancelTrainProposal(
	const FString& Message, bool bSetOperationState)
{
	UAcCharacterModel* Model = Owner->Model;
	const bool bWasActive = TrainProposal.bActive;
	TrainProposal = FAcCharacterTrainProposal{};
	if (Owner->RetailPages)
	{
		Owner->RetailPages->HideTrainConfirmation();
	}
	if (Owner->CharacterSheetWidget != nullptr)
	{
		Owner->CharacterSheetWidget->DismissTrainConfirmation();
	}
	if (bWasActive && Model != nullptr)
	{
		// A player's no is silent; the game ending the question says why (Message).
		SetOperationState(EAcCharacterOperationStatus::Cancelled,
			bSetOperationState ? Message : FString(), false);
	}
}

bool UAcCharacterOperationController::ActivateTrainConfirmationForDiagnostic(
	bool bConfirm)
{
	return TrainProposal.bActive &&
		Owner->CharacterSheetWidget != nullptr &&
		Owner->CharacterSheetWidget->
			ActivateTrainConfirmationForDiagnostic(bConfirm);
}

void UAcCharacterOperationController::TickExpireProposal()
{
	if (TrainProposal.bActive &&
		FPlatformTime::Seconds() >= TrainProposal.ExpiresAtSeconds)
	{
		CancelTrainProposal(TEXT("The question timed out, so nothing was trained."));
	}
}

void UAcCharacterOperationController::ProcessPendingResults()
{
	const FAcBridgeReader& Reader = *Owner->Subsystem->GetReader();
	FAcBridgeInputWriter* Writer = Owner->Subsystem->GetInputWriter();
	FAcCharacterOperationResultState Source;
	if (Reader.ReadCharacterOperationResult(LastCharacterResultSeq, Source))
	{
		bHasDiagnosticOperationResult = true;
		DiagnosticOperation = Source.Operation;
		DiagnosticTerminalState = Source.TerminalState;
		DiagnosticAfterValue = Source.AfterValue;
		ProcessOperationResult(Source);
		if (Reader.IsNative())
		{
			return;
		}
		PendingResultAckSeq = Source.PublishedSeq;
		PendingResultRequestSeq = Source.RequestSeq;
		PendingResultRequestId = Source.RequestId;
		PendingResultTerminalState = Source.TerminalState;
	}
	if (PendingResultAckSeq != 0u && Writer != nullptr &&
		Writer->AcknowledgeCharacterOperationResult(
			PendingResultAckSeq, PendingResultRequestSeq,
			PendingResultRequestId, PendingResultTerminalState))
	{
		PendingResultAckSeq = 0u;
		PendingResultRequestSeq = 0u;
		PendingResultRequestId = 0u;
		PendingResultTerminalState = 0u;
	}
}

void UAcCharacterOperationController::OnSnapshotApplied(bool bDifferentIdentity)
{
	if (bDifferentIdentity)
	{
		ClearLocalOperationForPlayerChange();
	}
	else if (TrainProposal.bActive)
	{
		// Regeneration and unrelated effects may advance the snapshot while the quote is unchanged.
		// Keep the original deadline and every quoted input; dispatch still requires this exact generation.
		if (const UAcCharacterModel* Model = Owner->Model;
			Model && static_cast<uint64>(Model->Generation) > TrainProposal.Generation)
		{
			TrainProposal.Generation = static_cast<uint64>(Model->Generation);
		}
		FString Reason;
		if (!IsTrainProposalCurrent(Reason))
		{
			CancelTrainProposal(Reason);
		}
	}
}

void UAcCharacterOperationController::OnBridgeLost()
{
	// What the loss ends is said once the world is back (TickNotices).
	CancelTrainProposal(TEXT("The game disconnected, so nothing was trained."));
	LastCharacterResultSeq = 0;
	PendingResultAckSeq = 0;
	PendingResultRequestSeq = 0;
	PendingResultRequestId = 0;
	PendingResultTerminalState = 0;
	bHasDiagnosticOperationResult = false;
	DiagnosticOperation = 0;
	DiagnosticTerminalState = 0;
	DiagnosticAfterValue = 0;
	if (PendingOperation.bActive)
	{
		QuarantinedOperation = PendingOperation;
		PendingOperation = FAcCharacterPendingOperation{};
		if (Owner->Model)
		{
			SetOperationState(
				EAcCharacterOperationStatus::Indeterminate,
				FString(TEXT("The game disconnected after the request went out. ")) + GAcRaisingPausedText,
				true);
		}
	}
}

void UAcCharacterOperationController::ProcessOperationResult(
	const FAcCharacterOperationResultState& Result)
{
	UAcCharacterModel* Model = Owner->Model;
	if (Model == nullptr)
	{
		return;
	}

	const FAcCharacterOperationIdentity ResultIdentity
	{
		Result.RequestSeq,
		Result.RequestId,
		Result.SubmittedBridgeEpoch,
		Result.SubmittedPlayerEpoch,
		Result.PlayerIid,
		Result.Operation,
		Result.TargetId
	};
	auto Matches = [&ResultIdentity](
		const FAcCharacterPendingOperation& Operation)
	{
		return Operation.bActive &&
			AcCharacterOperationIdentityMatches(
				{
					Operation.RequestSeq,
					Operation.RequestId,
					Operation.BridgeEpoch,
					Operation.PlayerEpoch,
					Operation.PlayerIid,
					Operation.Operation,
					Operation.TargetId
				},
				ResultIdentity);
	};
	const bool bMatchesPending = Matches(PendingOperation);
	const bool bMatchesQuarantine =
		!bMatchesPending && Matches(QuarantinedOperation);
	if (!bMatchesPending && !bMatchesQuarantine)
	{
		return;
	}

	FAcCharacterPendingOperation Completed =
		bMatchesPending ? PendingOperation : QuarantinedOperation;
	if (Result.TerminalState == AC_CHARACTER_TERMINAL_SUCCEEDED)
	{
		Completed.bHasSucceededTerminal = true;
		Completed.ObservedGeneration = Result.ObservedGeneration;
		if (bMatchesPending)
		{
			PendingOperation = Completed;
		}
		else
		{
			QuarantinedOperation = Completed;
		}
		ReconcileLocalOperation();
		return;
	}

	if (bMatchesPending)
	{
		PendingOperation = FAcCharacterPendingOperation{};
	}
	if (AcCharacterOperationTerminalClearsQuarantine(
			Result.TerminalState))
	{
		QuarantinedOperation = FAcCharacterPendingOperation{};
	}
	const FString ErrorMessage =
		AcCharacterOperationErrorText(
			Result.ErrorCode, Result.Operation);
	switch (Result.TerminalState)
	{
	case AC_CHARACTER_TERMINAL_REJECTED:
	case AC_CHARACTER_TERMINAL_INVALID_REQUEST:
		SetOperationState(
			EAcCharacterOperationStatus::Rejected,
			ErrorMessage, false);
		break;
	case AC_CHARACTER_TERMINAL_UNAVAILABLE:
		SetOperationState(
			EAcCharacterOperationStatus::Unavailable,
			ErrorMessage, false);
		break;
	case AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH:
		SetOperationState(
			EAcCharacterOperationStatus::Cancelled,
			Result.ErrorCode == AC_CHARACTER_ERROR_NONE
				? FString(TEXT("Nothing changed. Try again."))
				: (Result.ErrorCode == AC_CHARACTER_ERROR_BRIDGE_RESET
					? FString(TEXT("The game disconnected, so nothing changed."))
					: ErrorMessage),
			false);
		break;
	case AC_CHARACTER_TERMINAL_INDETERMINATE:
	default:
		QuarantinedOperation = Completed;
		QuarantinedOperation.bActive = true;
		SetOperationState(
			EAcCharacterOperationStatus::Indeterminate,
			ErrorMessage + TEXT(" ") + GAcRaisingPausedText,
			true);
		break;
	}
}

void UAcCharacterOperationController::ReconcileLocalOperation()
{
	UAcCharacterModel* Model = Owner->Model;
	if (Model == nullptr || !Model->bValid || !Model->bComplete)
	{
		return;
	}
	if (PendingOperation.bActive)
	{
		if (Model->PlayerEpoch != PendingOperation.PlayerEpoch ||
			Model->PlayerIid != PendingOperation.PlayerIid)
		{
			ClearLocalOperationForPlayerChange();
			return;
		}
		if (AcCharacterOperationSuccessReady(
				{
					PendingOperation.bHasSucceededTerminal,
					static_cast<uint64>(Model->Generation),
					PendingOperation.ObservedGeneration
				}))
		{
			// Success says nothing: the sheet shows the new value.
			PendingOperation = FAcCharacterPendingOperation{};
			SetOperationState(
				EAcCharacterOperationStatus::Succeeded, FString(), false);
		}
	}
	if (!QuarantinedOperation.bActive)
	{
		return;
	}
	if (Model->PlayerEpoch != QuarantinedOperation.PlayerEpoch ||
		Model->PlayerIid != QuarantinedOperation.PlayerIid)
	{
		ClearLocalOperationForPlayerChange();
		return;
	}
	if (static_cast<uint64>(Model->Generation) <=
		QuarantinedOperation.SubmittedGeneration)
	{
		return;
	}
	if (QuarantinedOperation.Operation ==
		AC_CHARACTER_OPERATION_TRAIN_SKILL)
	{
		FAcCharacterSkillValue Skill;
		const bool bFound = Model->FindSkill(
			static_cast<int32>(QuarantinedOperation.TargetId), Skill);
		const bool bExactCredits =
			QuarantinedOperation.ExactCost <=
				QuarantinedOperation.BeforeAvailableSkillCredits &&
			static_cast<uint32>(Model->AvailableSkillCredits) ==
				QuarantinedOperation.BeforeAvailableSkillCredits -
					static_cast<uint32>(
						QuarantinedOperation.ExactCost);
		const bool bExactTrain = bFound &&
			Skill.AdvancementClass ==
				EAcCharacterAdvancementClass::Trained &&
			static_cast<uint64>(Skill.InvestedXp) ==
				QuarantinedOperation.BeforeInvestedXp &&
			static_cast<uint64>(Model->AvailableXp) ==
				QuarantinedOperation.BeforeAvailableXp &&
			bExactCredits;
		if (bExactTrain)
		{
			QuarantinedOperation =
				FAcCharacterPendingOperation{};
			SetOperationState(
				EAcCharacterOperationStatus::Succeeded, FString(), false);
		}
		return;
	}

	uint32 CurrentValue = 0u;
	uint64 CurrentInvestedXp = 0u;
	bool bFound = false;
	if (QuarantinedOperation.Target ==
		EAcCharacterAdvancementTarget::Primary ||
		QuarantinedOperation.Target ==
		EAcCharacterAdvancementTarget::Vital)
	{
		FAcCharacterStatValue Value;
		bFound = QuarantinedOperation.Target ==
			EAcCharacterAdvancementTarget::Primary
				? Model->FindPrimary(
					static_cast<int32>(QuarantinedOperation.TargetId), Value)
				: Model->FindVital(
					static_cast<int32>(QuarantinedOperation.TargetId), Value);
		CurrentValue = bFound ? static_cast<uint32>(Value.BaseValue) : 0u;
		CurrentInvestedXp =
			bFound ? static_cast<uint64>(Value.InvestedXp) : 0u;
	}
	else if (QuarantinedOperation.Target ==
		EAcCharacterAdvancementTarget::Skill)
	{
		FAcCharacterSkillValue Value;
		bFound = Model->FindSkill(
			static_cast<int32>(QuarantinedOperation.TargetId), Value);
		bFound = bFound &&
			static_cast<uint32>(Value.AdvancementClass) ==
				QuarantinedOperation.AdvancementClass;
		CurrentValue = bFound
			? static_cast<uint32>(Value.BaseValue) : 0u;
		CurrentInvestedXp =
			bFound ? static_cast<uint64>(Value.InvestedXp) : 0u;
	}
	const uint32 Delta = bFound &&
		CurrentValue > QuarantinedOperation.BeforeValue
			? CurrentValue - QuarantinedOperation.BeforeValue : 0u;
	const bool bExactXp =
		QuarantinedOperation.BeforeAvailableXp >=
			QuarantinedOperation.ExactCost &&
		static_cast<uint64>(Model->AvailableXp) ==
			QuarantinedOperation.BeforeAvailableXp -
				QuarantinedOperation.ExactCost;
	const bool bExactInvestment =
		QuarantinedOperation.BeforeInvestedXp <=
			MAX_uint64 - QuarantinedOperation.ExactCost &&
		CurrentInvestedXp ==
			QuarantinedOperation.BeforeInvestedXp +
				QuarantinedOperation.ExactCost;
	if (Delta >= 1u &&
		Delta <= QuarantinedOperation.MaximumRaise &&
		bExactXp && bExactInvestment)
	{
		QuarantinedOperation = FAcCharacterPendingOperation{};
		SetOperationState(
			EAcCharacterOperationStatus::Succeeded, FString(), false);
	}
}

void UAcCharacterOperationController::ClearLocalOperationForPlayerChange()
{
	CancelTrainProposal(FString(), false);
	PendingOperation = FAcCharacterPendingOperation{};
	QuarantinedOperation = FAcCharacterPendingOperation{};
	if (Owner->Model != nullptr)
	{
		SetOperationState(
			EAcCharacterOperationStatus::Idle, FString(), false);
	}
}
