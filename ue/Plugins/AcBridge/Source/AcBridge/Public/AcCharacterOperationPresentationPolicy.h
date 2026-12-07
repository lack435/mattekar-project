#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

struct FAcCharacterOperationArrivalState
{
	bool bHasSucceededTerminal = false;
	uint64_t ModelGeneration = 0;
	uint64_t ObservedGeneration = 0;
};

struct FAcCharacterOperationIdentity
{
	uint32_t RequestSeq = 0;
	uint64_t RequestId = 0;
	uint32_t BridgeEpoch = 0;
	uint32_t PlayerEpoch = 0;
	uint32_t PlayerIid = 0;
	uint32_t Operation = 0;
	uint32_t TargetId = 0;
};

struct FAcCharacterTrainProposalPolicyInput
{
	bool bActive = false;
	double NowSeconds = 0.0;
	double ExpiresAtSeconds = 0.0;
	uint32_t BoundBridgeEpoch = 0;
	uint32_t CurrentBridgeEpoch = 0;
	uint32_t BoundPlayerEpoch = 0;
	uint32_t CurrentPlayerEpoch = 0;
	uint32_t BoundPlayerIid = 0;
	uint32_t CurrentPlayerIid = 0;
	uint64_t BoundGeneration = 0;
	uint64_t CurrentGeneration = 0;
	uint32_t BoundSkillId = 0;
	uint32_t CurrentSkillId = 0;
	uint32_t BoundBaseValue = 0;
	uint32_t CurrentBaseValue = 0;
	uint32_t BoundEffectiveValue = 0;
	uint32_t CurrentEffectiveValue = 0;
	uint32_t BoundAdvancementClass = 0;
	uint32_t CurrentAdvancementClass = 0;
	uint32_t BoundCreditCost = 0;
	uint32_t CurrentCreditCost = 0;
	uint32_t BoundAvailableCredits = 0;
	uint32_t CurrentAvailableCredits = 0;
	uint32_t CurrentRecordFlags = 0;
};

struct FAcCharacterPresentationIdentity
{
	bool bValid = false;
	uint32_t WriterPid = 0;
	uint32_t BridgeEpoch = 0;
	uint32_t PlayerEpoch = 0;
	uint32_t PlayerIid = 0;
	uint64_t Generation = 0;
};

inline bool AcCharacterOperationSuccessReady(
	const FAcCharacterOperationArrivalState& State)
{
	return State.bHasSucceededTerminal &&
		State.ModelGeneration >= State.ObservedGeneration;
}

inline bool AcCharacterOperationIdentityMatches(
	const FAcCharacterOperationIdentity& Expected,
	const FAcCharacterOperationIdentity& Actual)
{
	return Expected.RequestSeq != 0u &&
		Expected.RequestSeq == Actual.RequestSeq &&
		Expected.RequestId != 0u &&
		Expected.RequestId == Actual.RequestId &&
		Expected.BridgeEpoch != 0u &&
		Expected.BridgeEpoch == Actual.BridgeEpoch &&
		Expected.PlayerEpoch != 0u &&
		Expected.PlayerEpoch == Actual.PlayerEpoch &&
		Expected.PlayerIid != 0u &&
		Expected.PlayerIid == Actual.PlayerIid &&
		Expected.Operation != 0u &&
		Expected.Operation == Actual.Operation &&
		Expected.TargetId != 0u &&
		Expected.TargetId == Actual.TargetId;
}

inline bool AcCharacterOperationTerminalClearsQuarantine(
	uint32_t TerminalState)
{
	switch (TerminalState)
	{
	case AC_CHARACTER_TERMINAL_REJECTED:
	case AC_CHARACTER_TERMINAL_INVALID_REQUEST:
	case AC_CHARACTER_TERMINAL_UNAVAILABLE:
	case AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH:
		return true;
	default:
		return false;
	}
}

inline bool AcCharacterTrainProposalCurrent(
	const FAcCharacterTrainProposalPolicyInput& Input)
{
	return Input.bActive &&
		Input.NowSeconds < Input.ExpiresAtSeconds &&
		Input.BoundBridgeEpoch != 0u &&
		Input.BoundBridgeEpoch == Input.CurrentBridgeEpoch &&
		Input.BoundPlayerEpoch != 0u &&
		Input.BoundPlayerEpoch == Input.CurrentPlayerEpoch &&
		Input.BoundPlayerIid != 0u &&
		Input.BoundPlayerIid == Input.CurrentPlayerIid &&
		Input.BoundGeneration != 0u &&
		Input.BoundGeneration == Input.CurrentGeneration &&
		Input.BoundSkillId != 0u &&
		Input.BoundSkillId == Input.CurrentSkillId &&
		Input.BoundBaseValue == Input.CurrentBaseValue &&
		Input.BoundEffectiveValue == Input.CurrentEffectiveValue &&
		Input.BoundAdvancementClass ==
			AC_CHARACTER_CLASS_UNTRAINED &&
		Input.BoundAdvancementClass ==
			Input.CurrentAdvancementClass &&
		Input.BoundCreditCost == Input.CurrentCreditCost &&
		Input.BoundAvailableCredits ==
			Input.CurrentAvailableCredits &&
		(Input.CurrentRecordFlags &
			AC_CHARACTER_RECORD_TRAINABLE) != 0u;
}

inline bool AcCharacterPresentationNeedsRefresh(
	const FAcCharacterPresentationIdentity& Presented,
	const FAcCharacterPresentationIdentity& Current)
{
	return !Presented.bValid || !Current.bValid ||
		Presented.WriterPid == 0u ||
		Presented.WriterPid != Current.WriterPid ||
		Presented.BridgeEpoch != Current.BridgeEpoch ||
		Presented.PlayerEpoch != Current.PlayerEpoch ||
		Presented.PlayerIid != Current.PlayerIid ||
		Presented.Generation != Current.Generation;
}

inline bool AcCharacterOperationWriterChanged(
	uint32_t PresentedWriterPid, uint32_t CurrentWriterPid)
{
	return PresentedWriterPid != 0u && CurrentWriterPid != 0u &&
		PresentedWriterPid != CurrentWriterPid;
}
