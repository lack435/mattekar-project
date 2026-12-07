#include "../../ue/Plugins/AcBridge/Source/AcBridge/Public/AcCharacterOperationPresentationPolicy.h"

int main()
{
	FAcCharacterOperationArrivalState result_before_snapshot{};
	result_before_snapshot.bHasSucceededTerminal = true;
	result_before_snapshot.ModelGeneration = 11u;
	result_before_snapshot.ObservedGeneration = 12u;
	if (AcCharacterOperationSuccessReady(result_before_snapshot)) return 1;
	result_before_snapshot.ModelGeneration = 12u;
	if (!AcCharacterOperationSuccessReady(result_before_snapshot)) return 2;

	FAcCharacterOperationArrivalState snapshot_before_result{};
	snapshot_before_result.ModelGeneration = 12u;
	snapshot_before_result.ObservedGeneration = 12u;
	if (AcCharacterOperationSuccessReady(snapshot_before_result)) return 3;
	snapshot_before_result.bHasSucceededTerminal = true;
	if (!AcCharacterOperationSuccessReady(snapshot_before_result)) return 4;

	if (AcCharacterOperationWriterChanged(0u, 100u)) return 5;
	if (AcCharacterOperationWriterChanged(100u, 0u)) return 6;
	if (AcCharacterOperationWriterChanged(100u, 100u)) return 7;
	if (!AcCharacterOperationWriterChanged(100u, 101u)) return 8;

	const FAcCharacterOperationIdentity expected
	{
		17u, 0x123456789ABCDEF0ull, 6u, 4u,
		0x50000001u, 5u, 14u
	};
	FAcCharacterOperationIdentity actual = expected;
	if (!AcCharacterOperationIdentityMatches(expected, actual)) return 9;
	actual.RequestSeq = 18u;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 10;
	actual = expected;
	actual.RequestId++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 11;
	actual = expected;
	actual.BridgeEpoch++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 12;
	actual = expected;
	actual.PlayerEpoch++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 13;
	actual = expected;
	actual.PlayerIid++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 14;
	actual = expected;
	actual.Operation++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 15;
	actual = expected;
	actual.TargetId++;
	if (AcCharacterOperationIdentityMatches(expected, actual)) return 16;

	if (!AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_REJECTED)) return 17;
	if (!AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_INVALID_REQUEST)) return 18;
	if (!AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_UNAVAILABLE)) return 19;
	if (!AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_CANCELLED_BEFORE_DISPATCH)) return 20;
	if (AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_INDETERMINATE)) return 21;
	if (AcCharacterOperationTerminalClearsQuarantine(
			AC_CHARACTER_TERMINAL_SUCCEEDED)) return 22;

	FAcCharacterTrainProposalPolicyInput proposal{};
	proposal.bActive = true;
	proposal.NowSeconds = 10.0;
	proposal.ExpiresAtSeconds = 20.0;
	proposal.BoundBridgeEpoch = proposal.CurrentBridgeEpoch = 6u;
	proposal.BoundPlayerEpoch = proposal.CurrentPlayerEpoch = 4u;
	proposal.BoundPlayerIid = proposal.CurrentPlayerIid = 0x50000001u;
	proposal.BoundGeneration = proposal.CurrentGeneration = 22u;
	proposal.BoundSkillId = proposal.CurrentSkillId = 14u;
	proposal.BoundBaseValue = proposal.CurrentBaseValue = 50u;
	proposal.BoundEffectiveValue = proposal.CurrentEffectiveValue = 54u;
	proposal.BoundAdvancementClass =
		proposal.CurrentAdvancementClass =
			AC_CHARACTER_CLASS_UNTRAINED;
	proposal.BoundCreditCost = proposal.CurrentCreditCost = 4u;
	proposal.BoundAvailableCredits =
		proposal.CurrentAvailableCredits = 6u;
	proposal.CurrentRecordFlags =
		AC_CHARACTER_RECORD_VALID |
		AC_CHARACTER_RECORD_TRAINABLE;
	if (!AcCharacterTrainProposalCurrent(proposal)) return 23;
	proposal.NowSeconds = 20.0;
	if (AcCharacterTrainProposalCurrent(proposal)) return 24;
	proposal.NowSeconds = 10.0;
	proposal.CurrentGeneration++;
	if (AcCharacterTrainProposalCurrent(proposal)) return 25;
	proposal.CurrentGeneration = proposal.BoundGeneration;
	proposal.CurrentCreditCost++;
	if (AcCharacterTrainProposalCurrent(proposal)) return 26;
	proposal.CurrentCreditCost = proposal.BoundCreditCost;
	proposal.CurrentAvailableCredits--;
	if (AcCharacterTrainProposalCurrent(proposal)) return 27;
	proposal.CurrentAvailableCredits =
		proposal.BoundAvailableCredits;
	proposal.CurrentAdvancementClass =
		AC_CHARACTER_CLASS_TRAINED;
	if (AcCharacterTrainProposalCurrent(proposal)) return 28;
	proposal.CurrentAdvancementClass =
		AC_CHARACTER_CLASS_UNTRAINED;
	proposal.CurrentRecordFlags &=
		~AC_CHARACTER_RECORD_TRAINABLE;
	if (AcCharacterTrainProposalCurrent(proposal)) return 29;

	FAcCharacterPresentationIdentity presented{};
	FAcCharacterPresentationIdentity current{};
	current.bValid = true;
	current.WriterPid = 100u;
	current.BridgeEpoch = 6u;
	current.PlayerEpoch = 4u;
	current.PlayerIid = 0x50000001u;
	current.Generation = 22u;
	if (!AcCharacterPresentationNeedsRefresh(
			presented, current)) return 30;
	presented = current;
	if (AcCharacterPresentationNeedsRefresh(
			presented, current)) return 31;
	current.Generation++;
	if (!AcCharacterPresentationNeedsRefresh(
			presented, current)) return 32;
	current = presented;
	current.WriterPid++;
	if (!AcCharacterPresentationNeedsRefresh(
			presented, current)) return 33;

	return 0;
}
